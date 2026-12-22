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

// SECURITY: politique renvoyée en en-tête HTTP, en plus de celle de chaque
// page (le navigateur applique les deux). img-src 'self' sert uniquement à
// safe.html (image de la vue sûre) ; les autres pages l'interdisent dans leur
// propre politique.
constexpr char kContentSecurityPolicy[] =
    "default-src 'none'; script-src 'self'; style-src 'self'; "
    "connect-src 'none'; img-src 'self'; base-uri 'none'; form-action 'none'; "
    "frame-ancestors 'none'";

constexpr char kSafeFramePath[] = "safe-frame.bmp";

// Image de la vue sûre (lue sur le thread IO, écrite sur le thread UI).
std::mutex g_safe_frame_mutex;
std::shared_ptr<const std::string> g_safe_frame;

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

// Lecture d'une image en mémoire.
class FrameReadHandler : public CefReadHandler {
 public:
  explicit FrameReadHandler(std::shared_ptr<const std::string> data)
      : data_(std::move(data)) {}

  size_t Read(void* ptr, size_t size, size_t n) override {
    const size_t wanted = size * n;
    const size_t available = data_->size() - offset_;
    const size_t count = wanted < available ? wanted : available;
    std::memcpy(ptr, data_->data() + offset_, count);
    offset_ += count;
    return size ? count / size : 0;
  }
  int Seek(int64_t offset, int whence) override {
    int64_t base = 0;
    if (whence == SEEK_CUR) {
      base = static_cast<int64_t>(offset_);
    } else if (whence == SEEK_END) {
      base = static_cast<int64_t>(data_->size());
    }
    const int64_t target = base + offset;
    if (target < 0 || target > static_cast<int64_t>(data_->size())) {
      return -1;
    }
    offset_ = static_cast<size_t>(target);
    return 0;
  }
  int64_t Tell() override { return static_cast<int64_t>(offset_); }
  int Eof() override { return offset_ >= data_->size() ? 1 : 0; }
  bool MayBlock() override { return false; }

 private:
  std::shared_ptr<const std::string> data_;
  size_t offset_ = 0;

  IMPLEMENT_REFCOUNTING(FrameReadHandler);
};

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
    CefResponse::HeaderMap headers;
    headers.insert({"Content-Security-Policy", kContentSecurityPolicy});
    headers.insert({"X-Content-Type-Options", "nosniff"});
    headers.insert({"Cache-Control", "no-store"});

    // Image de la vue sûre (produite par le core, en mémoire).
    if (path == kSafeFramePath) {
      std::shared_ptr<const std::string> image;
      {
        std::lock_guard<std::mutex> lock(g_safe_frame_mutex);
        image = g_safe_frame;
      }
      if (!image) {
        return nullptr;
      }
      // L'image n'est jamais modifiée (une nouvelle image = un nouvel objet) :
      // le flux la partage sans copie.
      CefRefPtr<CefStreamReader> stream =
          CefStreamReader::CreateForHandler(new FrameReadHandler(image));
      return new CefStreamResourceHandler(200, "OK", "image/bmp", headers, stream);
    }

    // SECURITY: liste blanche stricte : uniquement les fichiers intégrés,
    // aucun accès au disque.
    const EmbeddedUiFile* file = FindFile(path);
    if (!file) {
      return nullptr;
    }

    CefRefPtr<CefStreamReader> stream = CefStreamReader::CreateForData(
        const_cast<unsigned char*>(file->data), file->size);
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

int SetSafeFrame(std::shared_ptr<const std::string> bmp) {
  static int last_number = 0;
  std::lock_guard<std::mutex> lock(g_safe_frame_mutex);
  g_safe_frame = std::move(bmp);
  return g_safe_frame ? ++last_number : 0;
}

}  // namespace gotthard
