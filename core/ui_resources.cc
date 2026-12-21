#include "core/ui_resources.h"

#include <cstring>
#include <mutex>
#include <set>

#include "include/cef_parser.h"
#include "include/cef_request.h"
#include "include/cef_response.h"
#include "include/cef_stream.h"
#include "include/wrapper/cef_stream_resource_handler.h"

namespace gotthard {

namespace {

// SECURITY: même politique que dans les pages, renvoyée aussi en en-tête HTTP.
constexpr char kContentSecurityPolicy[] =
    "default-src 'none'; script-src 'self'; style-src 'self'; "
    "connect-src 'none'; img-src 'none'; base-uri 'none'; form-action 'none'; "
    "frame-ancestors 'none'";

// Clients autorisés à recevoir les fichiers de l'interface. Le serveur de
// fichiers tourne sur un autre thread (IO) : accès protégé par un mutex.
std::mutex g_ui_clients_mutex;
std::set<CefClient*> g_ui_clients;

bool IsUiClient(CefRefPtr<CefClient> client) {
  if (!client) {
    return false;
  }
  std::lock_guard<std::mutex> lock(g_ui_clients_mutex);
  return g_ui_clients.count(client.get()) > 0;
}

const EmbeddedUiFile* FindFile(const std::string& path) {
  for (size_t i = 0; i < kEmbeddedUiFileCount; ++i) {
    if (path == kEmbeddedUiFiles[i].path) {
      return &kEmbeddedUiFiles[i];
    }
  }
  return nullptr;
}

// Sert les fichiers intégrés dans la DLL pour gotthard://ui/<fichier>.
class UiSchemeHandlerFactory : public CefSchemeHandlerFactory {
 public:
  UiSchemeHandlerFactory() = default;

  CefRefPtr<CefResourceHandler> Create(CefRefPtr<CefBrowser> browser,
                                       CefRefPtr<CefFrame> frame,
                                       const CefString& scheme_name,
                                       CefRefPtr<CefRequest> request) override {
    // SECURITY: uniquement pour les vues de l'interface, jamais pour une page
    // web (ni pour une requête sans navigateur).
    if (!browser || !IsUiClient(browser->GetHost()->GetClient())) {
      return nullptr;
    }
    if (request->GetMethod() != "GET") {
      return nullptr;
    }

    CefURLParts parts;
    if (!CefParseURL(request->GetURL(), parts)) {
      return nullptr;
    }
    std::string path = CefString(&parts.path).ToString();
    if (!path.empty() && path[0] == '/') {
      path.erase(0, 1);
    }
    // SECURITY: liste blanche stricte : uniquement les fichiers intégrés,
    // aucun accès au disque.
    const EmbeddedUiFile* file = FindFile(path);
    if (!file) {
      return nullptr;
    }

    CefRefPtr<CefStreamReader> stream = CefStreamReader::CreateForData(
        const_cast<unsigned char*>(file->data), file->size);
    CefResponse::HeaderMap headers;
    headers.insert({"Content-Security-Policy", kContentSecurityPolicy});
    headers.insert({"X-Content-Type-Options", "nosniff"});
    headers.insert({"Cache-Control", "no-store"});
    return new CefStreamResourceHandler(200, "OK", file->mime_type, headers,
                                        stream);
  }

 private:
  IMPLEMENT_REFCOUNTING(UiSchemeHandlerFactory);
};

}  // namespace

bool IsUiUrl(const std::string& url) {
  return url.compare(0, std::strlen(kUiOrigin), kUiOrigin) == 0;
}

void RegisterUiScheme(CefRawPtr<CefSchemeRegistrar> registrar) {
  // STANDARD : vraie origine (gotthard://ui) pour les modules JS.
  // SECURE : traité comme HTTPS.
  // SECURITY: DISPLAY_ISOLATED : une page d'un autre schéma (le web) ne peut
  // ni afficher ni ouvrir une page gotthard://.
  registrar->AddCustomScheme(kUiScheme, CEF_SCHEME_OPTION_STANDARD |
                                            CEF_SCHEME_OPTION_SECURE |
                                            CEF_SCHEME_OPTION_CORS_ENABLED |
                                            CEF_SCHEME_OPTION_DISPLAY_ISOLATED);
}

void RegisterUiSchemeHandler() {
  CefRegisterSchemeHandlerFactory(kUiScheme, "ui", new UiSchemeHandlerFactory());
}

void AddUiClient(CefClient* client) {
  std::lock_guard<std::mutex> lock(g_ui_clients_mutex);
  g_ui_clients.insert(client);
}

void RemoveUiClient(CefClient* client) {
  std::lock_guard<std::mutex> lock(g_ui_clients_mutex);
  g_ui_clients.erase(client);
}

}  // namespace gotthard
