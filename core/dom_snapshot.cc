#include "core/dom_snapshot.h"

#include <vector>

#include "include/cef_dom.h"
#include "include/cef_values.h"
#include "include/wrapper/cef_helpers.h"

#include "core/safe_engine_ipc.h"
#include "core/snapshot_writer.h"
#include "core/url_input.h"

namespace gotthard {

namespace {

// Messages entre le core et le processus de rendu d'un onglet.
//   demande : [id]
//   réponse : [id, état] ou, si l'état est kOk, [id, état, HTML en binaire]
constexpr char kRequestName[] = "gotthard.snapshot";
constexpr char kReplyName[] = "gotthard.snapshot_reply";

// SECURITY: limites de la copie. Même taille que ce qu'accepte le moteur ;
// nombre de nœuds visités borné pour ne pas bloquer l'onglet.
constexpr size_t kMaxSnapshotSize = safe_ipc::kMaxBinaryToEngine;
constexpr int kMaxSnapshotNodes = 500'000;

SnapshotWriter::Attributes ReadAttributes(CefRefPtr<CefDOMDocument> document,
                                          CefRefPtr<CefDOMNode> element) {
  CefDOMNode::AttributeMap present;
  element->GetElementAttributes(present);
  SnapshotWriter::Attributes attributes;
  for (const auto& [name, value] : present) {
    attributes[name.ToString()] = value.ToString();
  }
  // Lien relatif : complété ici, car la page peut changer l'adresse de départ
  // de ses liens (<base href>). Le core revérifie l'adresse à chaque clic.
  const auto href = attributes.find("href");
  if (href != attributes.end() && !href->second.empty() &&
      href->second.front() != '#') {
    href->second = document->GetCompleteURL(href->second).ToString();
  }
  return attributes;
}

// Copie toute la page. Retourne false si elle est trop grande.
//
// Sans récursion : un script peut créer une page très profonde.
// SECURITY: GetValue() n'est appelée que sur du texte. Sur un champ de
// formulaire, elle retournerait ce que l'utilisateur a tapé (mot de passe).
bool CopyPage(CefRefPtr<CefDOMDocument> document, SnapshotWriter& writer) {
  std::vector<CefRefPtr<CefDOMNode>> parents;
  CefRefPtr<CefDOMNode> root = document->GetDocument();
  CefRefPtr<CefDOMNode> node = root ? root->GetFirstChild() : nullptr;
  int visited = 0;
  while (node || !parents.empty()) {
    if (!node) {
      // Fin de l'élément : on continue avec celui qui le suit.
      writer.EndElement();
      node = parents.back()->GetNextSibling();
      parents.pop_back();
    } else if (node->IsElement() &&
               writer.StartElement(node->GetElementTagName().ToString(),
                                   ReadAttributes(document, node))) {
      parents.push_back(node);
      node = node->GetFirstChild();
    } else {
      if (node->IsText()) {
        writer.Text(node->GetValue().ToString());
      }
      node = node->GetNextSibling();
    }
    if (writer.too_large() || ++visited > kMaxSnapshotNodes) {
      return false;
    }
  }
  return true;
}

void SendReply(CefRefPtr<CefFrame> frame, int id, SnapshotStatus status,
               const std::string& html) {
  CefRefPtr<CefProcessMessage> message = CefProcessMessage::Create(kReplyName);
  CefRefPtr<CefListValue> arguments = message->GetArgumentList();
  arguments->SetInt(0, id);
  arguments->SetInt(1, static_cast<int>(status));
  if (status == SnapshotStatus::kOk) {
    arguments->SetBinary(2, CefBinaryValue::Create(html.data(), html.size()));
  }
  frame->SendProcessMessage(PID_BROWSER, message);
}

// Lit la page dans le processus de rendu, puis répond au core.
class SnapshotVisitor : public CefDOMVisitor {
 public:
  SnapshotVisitor(CefRefPtr<CefFrame> frame, int id) : frame_(frame), id_(id) {}

  void Visit(CefRefPtr<CefDOMDocument> document) override {
    if (!document || !IsWebPage(document)) {
      SendReply(frame_, id_, SnapshotStatus::kUnavailable, std::string());
      return;
    }
    SnapshotWriter writer(kMaxSnapshotSize);
    if (!CopyPage(document, writer)) {
      SendReply(frame_, id_, SnapshotStatus::kTooLarge, std::string());
    } else if (writer.html().empty()) {
      SendReply(frame_, id_, SnapshotStatus::kUnavailable, std::string());
    } else {
      SendReply(frame_, id_, SnapshotStatus::kOk, writer.html());
    }
  }

 private:
  // Une page http(s) en HTML : ni page d'erreur, ni lecteur PDF.
  bool IsWebPage(CefRefPtr<CefDOMDocument> document) const {
    const CefDOMDocument::Type type = document->GetType();
    return (type == DOM_DOCUMENT_TYPE_HTML ||
            type == DOM_DOCUMENT_TYPE_XHTML) &&
           IsAllowedWebUrl(frame_->GetURL().ToString());
  }

  CefRefPtr<CefFrame> frame_;
  int id_;

  IMPLEMENT_REFCOUNTING(SnapshotVisitor);
};

}  // namespace

void RequestDomSnapshot(CefRefPtr<CefFrame> frame, int id) {
  CEF_REQUIRE_UI_THREAD();
  if (!frame || !frame->IsValid()) {
    return;
  }
  CefRefPtr<CefProcessMessage> message = CefProcessMessage::Create(kRequestName);
  message->GetArgumentList()->SetInt(0, id);
  frame->SendProcessMessage(PID_RENDERER, message);
}

std::optional<DomSnapshot> ParseDomSnapshotReply(
    CefRefPtr<CefFrame> frame,
    CefProcessId source_process,
    CefRefPtr<CefProcessMessage> message) {
  CEF_REQUIRE_UI_THREAD();
  if (source_process != PID_RENDERER || !frame || !frame->IsMain() ||
      message->GetName().ToString() != kReplyName) {
    return std::nullopt;
  }
  CefRefPtr<CefListValue> arguments = message->GetArgumentList();
  if (!arguments || arguments->GetSize() < 2 ||
      arguments->GetType(0) != VTYPE_INT || arguments->GetType(1) != VTYPE_INT) {
    return std::nullopt;
  }

  DomSnapshot snapshot;
  snapshot.id = arguments->GetInt(0);
  const int status = arguments->GetInt(1);
  if (status == static_cast<int>(SnapshotStatus::kTooLarge) ||
      status == static_cast<int>(SnapshotStatus::kUnavailable)) {
    if (arguments->GetSize() != 2) {
      return std::nullopt;
    }
    snapshot.status = static_cast<SnapshotStatus>(status);
    return snapshot;
  }
  if (status != static_cast<int>(SnapshotStatus::kOk) ||
      arguments->GetSize() != 3 || arguments->GetType(2) != VTYPE_BINARY) {
    return std::nullopt;
  }
  CefRefPtr<CefBinaryValue> html = arguments->GetBinary(2);
  if (!html || html->GetSize() == 0 || html->GetSize() > kMaxSnapshotSize) {
    return std::nullopt;
  }
  snapshot.status = SnapshotStatus::kOk;
  snapshot.html.assign(static_cast<const char*>(html->GetRawData()),
                       html->GetSize());
  return snapshot;
}

bool HandleDomSnapshotRequest(CefRefPtr<CefFrame> frame,
                              CefProcessId source_process,
                              CefRefPtr<CefProcessMessage> message) {
  if (source_process != PID_BROWSER ||
      message->GetName().ToString() != kRequestName) {
    return false;
  }
  CEF_REQUIRE_RENDERER_THREAD();
  CefRefPtr<CefListValue> arguments = message->GetArgumentList();
  if (frame && frame->IsMain() && arguments && arguments->GetSize() == 1 &&
      arguments->GetType(0) == VTYPE_INT) {
    frame->VisitDOM(new SnapshotVisitor(frame, arguments->GetInt(0)));
  }
  return true;
}

}  // namespace gotthard
