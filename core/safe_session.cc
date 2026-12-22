#include "core/safe_session.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <initializer_list>
#include <optional>

#include "include/base/cef_logging.h"
#include "include/cef_parser.h"
#include "include/cef_request.h"
#include "include/cef_response.h"
#include "include/wrapper/cef_helpers.h"

#include "core/safe_engine_ipc.h"
#include "core/url_input.h"

namespace gotthard {

namespace {

// SECURITY: taille maximale d'une page téléchargée pour la vue sûre.
constexpr size_t kMaxPageSize = safe_ipc::kMaxBinaryToEngine;
constexpr int kMaxRedirects = 5;
constexpr size_t kMaxTitleBytes = 4096;
constexpr size_t kMaxHrefBytes = 8 * 1024;
constexpr int kMaxScroll = 10'000'000;

// SECURITY: le message ne contient que les clés attendues, rien d'autre.
bool HasExactKeys(CefRefPtr<CefDictionaryValue> message,
                  std::initializer_list<const char*> keys) {
  CefDictionaryValue::KeyList present;
  if (!message->GetKeys(present) || present.size() != keys.size()) {
    return false;
  }
  for (const char* key : keys) {
    if (!message->HasKey(key)) {
      return false;
    }
  }
  return true;
}

bool GetInt(CefRefPtr<CefDictionaryValue> message, const char* key, int min, int max, int* out) {
  if (message->GetType(key) != VTYPE_INT) {
    return false;
  }
  const int value = message->GetInt(key);
  if (value < min || value > max) {
    return false;
  }
  *out = value;
  return true;
}

bool GetString(CefRefPtr<CefDictionaryValue> message, const char* key, size_t max_bytes, std::string* out) {
  if (message->GetType(key) != VTYPE_STRING) {
    return false;
  }
  *out = message->GetString(key).ToString();
  return out->size() <= max_bytes;
}

void AppendLe(std::string& out, uint32_t value, int bytes) {
  for (int i = 0; i < bytes; ++i) {
    out.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
  }
}

// Image BGRA (lignes de haut en bas) -> fichier BMP 32 bits, que la page
// gotthard://ui/safe.html affiche avec une simple balise <img>.
std::string MakeBmp(int width, int height, const std::string& pixels) {
  std::string bmp;
  bmp.reserve(54 + pixels.size());
  bmp += "BM";
  AppendLe(bmp, static_cast<uint32_t>(54 + pixels.size()), 4);
  AppendLe(bmp, 0, 4);
  AppendLe(bmp, 54, 4);                                   // début des pixels
  AppendLe(bmp, 40, 4);                                   // BITMAPINFOHEADER
  AppendLe(bmp, static_cast<uint32_t>(width), 4);
  AppendLe(bmp, static_cast<uint32_t>(-height), 4);       // négatif : de haut en bas
  AppendLe(bmp, 1, 2);                                    // plans
  AppendLe(bmp, 32, 2);                                   // bits par pixel
  AppendLe(bmp, 0, 4);                                    // BI_RGB
  AppendLe(bmp, static_cast<uint32_t>(pixels.size()), 4);
  AppendLe(bmp, 2835, 4);
  AppendLe(bmp, 2835, 4);
  AppendLe(bmp, 0, 4);
  AppendLe(bmp, 0, 4);
  bmp += pixels;
  return bmp;
}

std::string EscapeHtml(const std::string& text) {
  std::string out;
  out.reserve(text.size() + text.size() / 8);
  for (char c : text) {
    switch (c) {
      case '&': out += "&amp;"; break;
      case '<': out += "&lt;"; break;
      case '>': out += "&gt;"; break;
      default: out.push_back(c);
    }
  }
  return out;
}

std::string ToLowerAscii(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return text;
}

// Téléchargement d'une page pour la vue sûre.
//
// SECURITY: sans UR_FLAG_ALLOW_STORED_CREDENTIALS : aucun cookie envoyé ni
// enregistré, aucun identifiant. Sans cache disque. Les redirections ne sont
// pas suivies automatiquement : SafeSession vérifie chacune (http/https).
class SafeFetcher : public CefURLRequestClient {
 public:
  SafeFetcher(CefRefPtr<SafeSession> session, int fetch_id)
      : session_(session), fetch_id_(fetch_id) {}

  void OnRequestComplete(CefRefPtr<CefURLRequest> request) override {
    CefRefPtr<CefResponse> response = request->GetResponse();
    result_.complete = request->GetRequestStatus() == UR_SUCCESS && !result_.too_large;
    result_.error_code = static_cast<int>(request->GetRequestError());
    if (response) {
      result_.status = response->GetStatus();
      result_.mime_type = ToLowerAscii(response->GetMimeType().ToString());
      result_.location = response->GetHeaderByName("Location").ToString();
    }
    CefRefPtr<SafeSession> session = session_;
    session_ = nullptr;  // casse le cycle session -> requête -> client
    if (session) {
      session->OnFetchDone(fetch_id_, result_);
    }
  }

  void OnDownloadData(CefRefPtr<CefURLRequest> request, const void* data, size_t length) override {
    if (result_.too_large) {
      return;
    }
    if (result_.body.size() + length > kMaxPageSize) {
      result_.too_large = true;
      result_.body.clear();
      request->Cancel();
      return;
    }
    result_.body.append(static_cast<const char*>(data), length);
  }

  void OnUploadProgress(CefRefPtr<CefURLRequest>, int64_t, int64_t) override {}
  void OnDownloadProgress(CefRefPtr<CefURLRequest>, int64_t, int64_t) override {}

  // SECURITY: jamais d'identifiants (pas de fenêtre de connexion HTTP).
  bool GetAuthCredentials(bool, const CefString&, int, const CefString&, const CefString&,
                          CefRefPtr<CefAuthCallback>) override {
    return false;
  }

 private:
  CefRefPtr<SafeSession> session_;
  int fetch_id_;
  FetchResult result_;

  IMPLEMENT_REFCOUNTING(SafeFetcher);
};

}  // namespace

SafeSession::SafeSession(int tab_id, SafeSessionObserver* observer)
    : tab_id_(tab_id), observer_(observer) {}

void SafeSession::Navigate(const std::string& url) {
  CEF_REQUIRE_UI_THREAD();
  // SECURITY: même règle que pour la vue normale.
  std::optional<std::string> normalized = NormalizeWebUrl(url);
  if (!normalized || !observer_) {
    return;
  }
  if (!history_.empty()) {
    history_.resize(history_index_ + 1);  // oublie les pages « suivantes »
  }
  history_.push_back(*normalized);
  history_index_ = history_.size() - 1;
  StartFetch(*normalized, 0);
}

void SafeSession::Reload() {
  if (!history_.empty()) {
    StartFetch(history_[history_index_], 0);
  }
}

void SafeSession::GoBack() {
  if (history_index_ > 0) {
    --history_index_;
    StartFetch(history_[history_index_], 0);
  }
}

void SafeSession::GoForward() {
  if (history_index_ + 1 < history_.size()) {
    ++history_index_;
    StartFetch(history_[history_index_], 0);
  }
}

void SafeSession::StartFetch(const std::string& url, int redirects) {
  CEF_REQUIRE_UI_THREAD();
  if (request_) {
    request_->Cancel();
    request_ = nullptr;
  }
  ++fetch_id_;
  fetch_url_ = url;
  fetch_redirects_ = redirects;
  url_ = url;
  if (redirects == 0) {
    title_.clear();
  }
  SetStatus(SafeStatus::kLoading, "Chargement en vue sûre…");

  CefRefPtr<CefRequest> request = CefRequest::Create();
  request->SetURL(url);
  request->SetMethod("GET");
  request->SetFlags(UR_FLAG_DISABLE_CACHE | UR_FLAG_STOP_ON_REDIRECT);
  request_ = CefURLRequest::Create(request, new SafeFetcher(this, fetch_id_), nullptr);
}

void SafeSession::OnFetchDone(int fetch_id, const FetchResult& result) {
  CEF_REQUIRE_UI_THREAD();
  if (fetch_id != fetch_id_ || !observer_) {
    return;  // ancien téléchargement (annulé ou remplacé)
  }
  request_ = nullptr;

  // Redirection : chaque nouvelle adresse est vérifiée.
  if (result.status >= 300 && result.status < 400 && !result.location.empty()) {
    CefString resolved;
    if (fetch_redirects_ >= kMaxRedirects ||
        !CefResolveURL(fetch_url_, result.location, resolved) ||
        !IsAllowedWebUrl(resolved.ToString())) {
      SetStatus(SafeStatus::kError, "Redirection refusée par la vue sûre.");
      return;
    }
    if (!history_.empty()) {
      history_[history_index_] = resolved.ToString();
    }
    StartFetch(resolved.ToString(), fetch_redirects_ + 1);
    return;
  }
  if (result.too_large) {
    SetStatus(SafeStatus::kError, "Page trop grande pour la vue sûre (5 Mo au maximum).");
    return;
  }
  if (!result.complete) {
    SetStatus(SafeStatus::kError, "Page inaccessible (erreur " + std::to_string(result.error_code) + ").");
    return;
  }
  if (result.mime_type == "text/html" || result.mime_type == "application/xhtml+xml") {
    ShowPage(result.body);
  } else if (result.mime_type == "text/plain") {
    ShowPage("<pre>" + EscapeHtml(result.body) + "</pre>");
  } else {
    // Le type vient du serveur : affiché en texte brut uniquement.
    SetStatus(SafeStatus::kError, "Ce type de contenu ne s'affiche pas en vue sûre : " +
                                      result.mime_type.substr(0, 100));
  }
}

bool SafeSession::EnsureEngine() {
  if (engine_) {
    return true;
  }
  engine_ = new SafeEngineHost(this);
  std::string error;
  if (!engine_->Start(&error)) {
    LOG(WARNING) << "safe-engine non lancé : " << error;
    engine_ = nullptr;
    SetStatus(SafeStatus::kError, "Le moteur de la vue sûre n'a pas pu démarrer dans sa sandbox.");
    return false;
  }
  loads_pending_ = 0;
  render_in_flight_ = false;
  render_dirty_ = false;
  return true;
}

void SafeSession::ShowPage(const std::string& html) {
  if (!EnsureEngine()) {
    return;
  }
  page_loaded_ = false;
  page_url_ = url_;
  scroll_y_ = 0;
  document_height_ = 0;
  ++loads_pending_;
  // snapshot : false = page retéléchargée (mode sûr). Le mode lecture
  // (étape 6) enverra true.
  engine_->Send(R"({"type":"load","snapshot":false})", html);
}

void SafeSession::SetViewport(int width, int height, int scale) {
  CEF_REQUIRE_UI_THREAD();
  if (width == width_ && height == height_ && scale == scale_) {
    return;
  }
  width_ = width;
  height_ = height;
  scale_ = scale;
  RequestRender();
}

void SafeSession::ScrollBy(int delta) {
  CEF_REQUIRE_UI_THREAD();
  if (!page_loaded_ || scale_ <= 0) {
    return;
  }
  const int visible = height_ * 100 / scale_;
  const int max_scroll = std::clamp(document_height_ - visible, 0, kMaxScroll);
  const long long wanted = static_cast<long long>(scroll_y_) + delta;
  const int next = static_cast<int>(std::clamp<long long>(wanted, 0, max_scroll));
  if (next == scroll_y_) {
    return;
  }
  scroll_y_ = next;
  RequestRender();
}

void SafeSession::Click(int x, int y) {
  CEF_REQUIRE_UI_THREAD();
  if (engine_ && page_loaded_) {
    engine_->Send(R"({"type":"click","x":)" + std::to_string(x) + R"(,"y":)" + std::to_string(y) + "}");
  }
}

void SafeSession::RequestRender() {
  if (!engine_ || !page_loaded_ || width_ <= 0 || height_ <= 0) {
    return;
  }
  if (render_in_flight_) {
    render_dirty_ = true;  // une seule demande à la fois ; la suivante après
    return;
  }
  render_in_flight_ = true;
  requested_width_ = width_;
  requested_height_ = height_;
  engine_->Send(R"({"type":"render","width":)" + std::to_string(width_) +
                R"(,"height":)" + std::to_string(height_) +
                R"(,"scroll_y":)" + std::to_string(scroll_y_) +
                R"(,"scale":)" + std::to_string(scale_) + "}");
}

void SafeSession::OnEngineMessage(const std::string& type,
                                  CefRefPtr<CefDictionaryValue> message,
                                  std::string binary) {
  CEF_REQUIRE_UI_THREAD();
  if (!observer_) {
    return;
  }
  // SECURITY: seul "frame" peut porter des données binaires, et chaque
  // message doit avoir exactement ses champs, du bon type, dans les limites.
  if (type != "frame" && !binary.empty()) {
    FailEngine("message invalide du moteur");
    return;
  }
  if (type == "ready") {
    int protocol = 0;
    if (!HasExactKeys(message, {"type", "protocol"}) ||
        !GetInt(message, "protocol", 1, 1, &protocol)) {
      FailEngine("version du moteur incompatible");
    }
  } else if (type == "pong") {
    int id = 0;
    if (!HasExactKeys(message, {"type", "id"}) || !GetInt(message, "id", 0, INT32_MAX, &id)) {
      FailEngine("message invalide du moteur");
    }
  } else if (type == "loaded") {
    std::string title;
    if (!HasExactKeys(message, {"type", "title"}) ||
        !GetString(message, "title", kMaxTitleBytes, &title) || loads_pending_ <= 0) {
      FailEngine("message invalide du moteur");
      return;
    }
    if (--loads_pending_ > 0) {
      return;  // une page plus récente est déjà en route
    }
    page_loaded_ = true;
    title_ = title;  // Donnée du web : affichée en texte brut uniquement.
    SetStatus(SafeStatus::kReady, std::string());
    RequestRender();
  } else if (type == "frame") {
    int width = 0;
    int height = 0;
    int scroll_y = 0;
    int document_height = 0;
    if (!HasExactKeys(message, {"type", "width", "height", "scroll_y", "document_height"}) ||
        !GetInt(message, "width", requested_width_, requested_width_, &width) ||
        !GetInt(message, "height", requested_height_, requested_height_, &height) ||
        !GetInt(message, "scroll_y", 0, kMaxScroll, &scroll_y) ||
        !GetInt(message, "document_height", 0, 2'000'000, &document_height) ||
        !render_in_flight_ ||
        binary.size() != static_cast<size_t>(width) * static_cast<size_t>(height) * 4) {
      FailEngine("image invalide du moteur");
      return;
    }
    render_in_flight_ = false;
    if (loads_pending_ > 0) {
      return;  // image de l'ancienne page
    }
    document_height_ = document_height;
    if (!render_dirty_) {
      scroll_y_ = scroll_y;
    }
    frame_ = std::make_shared<const std::string>(MakeBmp(width, height, binary));
    ++frame_sequence_;
    observer_->OnSafeFrameReady(tab_id_);
    if (render_dirty_) {
      render_dirty_ = false;
      RequestRender();
    }
  } else if (type == "navigate_request") {
    std::string href;
    if (!HasExactKeys(message, {"type", "href"}) || !GetString(message, "href", kMaxHrefBytes, &href)) {
      FailEngine("message invalide du moteur");
      return;
    }
    // SECURITY: le lien vient de la page. Le core le complète avec
    // l'analyseur de Chromium puis n'accepte que http/https. Base : la page
    // affichée (url_ peut déjà être celle d'un chargement en cours).
    CefString resolved;
    if (CefResolveURL(page_url_, href, resolved) && IsAllowedWebUrl(resolved.ToString())) {
      Navigate(resolved.ToString());
    }
  } else {
    FailEngine("message inconnu du moteur");
  }
}

void SafeSession::OnEngineFailed(const std::string& reason) {
  CEF_REQUIRE_UI_THREAD();
  LOG(WARNING) << "safe-engine arrêté : " << reason;
  engine_ = nullptr;
  page_loaded_ = false;
  render_in_flight_ = false;
  loads_pending_ = 0;
  SetStatus(SafeStatus::kError, "Le moteur de la vue sûre s'est arrêté. Rechargez la page pour réessayer.");
}

void SafeSession::FailEngine(const std::string& message) {
  if (engine_) {
    engine_->Stop();
  }
  OnEngineFailed(message);
}

void SafeSession::SetStatus(SafeStatus status, const std::string& message) {
  status_ = status;
  message_ = message;
  Notify();
}

void SafeSession::Notify() {
  if (observer_) {
    observer_->OnSafeSessionChanged(tab_id_);
  }
}

void SafeSession::Shutdown() {
  CEF_REQUIRE_UI_THREAD();
  observer_ = nullptr;
  ++fetch_id_;
  if (request_) {
    request_->Cancel();
    request_ = nullptr;
  }
  if (engine_) {
    engine_->Stop();
    engine_ = nullptr;
  }
}

}  // namespace gotthard
