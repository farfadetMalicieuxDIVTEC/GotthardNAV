#include "core/page_pauser.h"

#include <algorithm>
#include <iterator>
#include <vector>

#include "include/base/cef_logging.h"
#include "include/cef_devtools_message_observer.h"
#include "include/cef_parser.h"
#include "include/wrapper/cef_helpers.h"

namespace gotthard {

namespace {

// Les réponses contiennent l'adresse et le titre de chaque page (2 Mio au
// maximum par adresse dans Chromium).
constexpr size_t kMaxReplySize = 64 * 1024 * 1024;

}  // namespace

// Garde la réponse à la commande en cours. Les autres messages (événements,
// réponses tardives) sont jetés sans être lus.
// SECURITY: les réponses contiennent des textes venant du web. On n'y lit que
// des identifiants créés par Chromium.
class PagePauser::ReplyCatcher : public CefDevToolsMessageObserver {
 public:
  ReplyCatcher() = default;

  void Expect(int id) {
    expected_id_ = id;
    result_ = nullptr;
  }

  CefRefPtr<CefDictionaryValue> Take() {
    expected_id_ = 0;
    CefRefPtr<CefDictionaryValue> result = result_;
    result_ = nullptr;
    return result;
  }

  bool OnDevToolsMessage(CefRefPtr<CefBrowser> browser,
                         const void* message,
                         size_t message_size) override {
    if (expected_id_ == 0 || message_size > kMaxReplySize) {
      return true;  // true = message traité
    }
    CefRefPtr<CefValue> value = CefParseJSON(message, message_size, JSON_PARSER_RFC);
    if (value && value->GetType() == VTYPE_DICTIONARY) {
      CefRefPtr<CefDictionaryValue> reply = value->GetDictionary();
      if (reply->GetType("id") == VTYPE_INT && reply->GetInt("id") == expected_id_ &&
          reply->GetType("result") == VTYPE_DICTIONARY) {
        result_ = reply->GetDictionary("result")->Copy(false);
      }
    }
    return true;
  }

 private:
  int expected_id_ = 0;  // 0 : aucune commande en cours.
  CefRefPtr<CefDictionaryValue> result_;

  IMPLEMENT_REFCOUNTING(ReplyCatcher);
};

PagePauser::PagePauser(CefRefPtr<CefBrowser> ui_browser)
    : ui_browser_(ui_browser), replies_(new ReplyCatcher()) {
  CEF_REQUIRE_UI_THREAD();
  registration_ = ui_browser_->GetHost()->AddDevToolsMessageObserver(replies_);
}

PagePauser::~PagePauser() = default;

std::set<std::string> PagePauser::ListPages() {
  CEF_REQUIRE_UI_THREAD();
  std::set<std::string> pages;
  CefRefPtr<CefDictionaryValue> result =
      Call("Target.getTargets", CefDictionaryValue::Create(), std::string());
  if (!result || result->GetType("targetInfos") != VTYPE_LIST) {
    return pages;
  }
  CefRefPtr<CefListValue> targets = result->GetList("targetInfos");
  for (size_t i = 0; i < targets->GetSize(); ++i) {
    if (targets->GetType(i) != VTYPE_DICTIONARY) {
      continue;
    }
    CefRefPtr<CefDictionaryValue> target = targets->GetDictionary(i);
    if (target->GetType("type") == VTYPE_STRING && target->GetString("type") == "page" &&
        target->GetType("targetId") == VTYPE_STRING) {
      pages.insert(target->GetString("targetId").ToString());
    }
  }
  return pages;
}

std::string PagePauser::FindNewPage(const std::set<std::string>& before) {
  const std::set<std::string> pages = ListPages();
  std::vector<std::string> added;
  std::set_difference(pages.begin(), pages.end(), before.begin(), before.end(),
                      std::back_inserter(added));
  if (added.size() != 1) {
    LOG(WARNING) << "Onglet sans mise en pause : " << added.size() << " nouvelles pages";
    return std::string();
  }
  return added.front();
}

void PagePauser::SetPaused(const std::string& page_id, bool paused) {
  CEF_REQUIRE_UI_THREAD();
  if (page_id.empty()) {
    return;
  }
  CefRefPtr<CefDictionaryValue> attach = CefDictionaryValue::Create();
  attach->SetString("targetId", page_id);
  attach->SetBool("flatten", true);
  CefRefPtr<CefDictionaryValue> attached = Call("Target.attachToTarget", attach, std::string());
  if (!attached || attached->GetType("sessionId") != VTYPE_STRING) {
    LOG(WARNING) << "Mise en pause impossible";
    return;
  }
  const std::string session_id = attached->GetString("sessionId").ToString();

  CefRefPtr<CefDictionaryValue> state = CefDictionaryValue::Create();
  state->SetString("state", paused ? "frozen" : "active");
  Call("Page.setWebLifecycleState", state, session_id);

  CefRefPtr<CefDictionaryValue> detach = CefDictionaryValue::Create();
  detach->SetString("sessionId", session_id);
  Call("Target.detachFromTarget", detach, std::string());
}

CefRefPtr<CefDictionaryValue> PagePauser::Call(const std::string& method,
                                               CefRefPtr<CefDictionaryValue> params,
                                               const std::string& session_id) {
  CefRefPtr<CefDictionaryValue> message = CefDictionaryValue::Create();
  message->SetInt("id", ++last_id_);
  message->SetString("method", method);
  message->SetDictionary("params", params);
  if (!session_id.empty()) {
    message->SetString("sessionId", session_id);
  }
  CefRefPtr<CefValue> value = CefValue::Create();
  value->SetDictionary(message);
  const std::string json = CefWriteJSON(value, JSON_WRITER_DEFAULT).ToString();

  replies_->Expect(last_id_);
  ui_browser_->GetHost()->SendDevToolsMessage(json.data(), json.size());
  return replies_->Take();
}

}  // namespace gotthard
