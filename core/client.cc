#include "core/client.h"

#include <string>

#include "include/cef_app.h"
#include "include/views/cef_browser_view.h"
#include "include/views/cef_textfield.h"
#include "include/views/cef_window.h"
#include "include/wrapper/cef_helpers.h"

#include "core/main_window.h"
#include "core/url_input.h"

namespace gotthard {

namespace {

constexpr char kAppName[] = "gotthard";

// Retrouve la fenêtre qui contient la vue de ce navigateur.
CefRefPtr<CefWindow> GetWindowForBrowser(CefRefPtr<CefBrowser> browser) {
  CefRefPtr<CefBrowserView> browser_view = CefBrowserView::GetForBrowser(browser);
  return browser_view ? browser_view->GetWindow() : nullptr;
}

}  // namespace

void Client::OnAddressChange(CefRefPtr<CefBrowser> browser,
                             CefRefPtr<CefFrame> frame,
                             const CefString& url) {
  CEF_REQUIRE_UI_THREAD();
  if (!frame->IsMain()) {
    return;
  }
  CefRefPtr<CefWindow> window = GetWindowForBrowser(browser);
  if (!window) {
    return;
  }
  CefRefPtr<CefView> view = window->GetViewForID(MainWindow::kAddressBarId);
  if (!view || !view->AsTextfield()) {
    return;
  }
  // La page vide de démarrage n'affiche rien dans la barre d'adresse.
  const std::string address = url.ToString();
  SetTextfieldText(view->AsTextfield(), address == "about:blank" ? "" : address);
}

void Client::OnTitleChange(CefRefPtr<CefBrowser> browser,
                           const CefString& title) {
  CEF_REQUIRE_UI_THREAD();
  CefRefPtr<CefWindow> window = GetWindowForBrowser(browser);
  if (!window) {
    return;
  }
  // Le titre vient de la page web : il n'est affiché que comme texte brut
  // dans la barre de titre native, jamais interprété.
  if (title.empty()) {
    window->SetTitle(kAppName);
  } else {
    window->SetTitle(title.ToString() + " - " + kAppName);
  }
}

bool Client::OnBeforePopup(CefRefPtr<CefBrowser> browser,
                           CefRefPtr<CefFrame> frame,
                           int popup_id,
                           const CefString& target_url,
                           const CefString& target_frame_name,
                           WindowOpenDisposition target_disposition,
                           bool user_gesture,
                           const CefPopupFeatures& popupFeatures,
                           CefWindowInfo& windowInfo,
                           CefRefPtr<CefClient>& client,
                           CefBrowserSettings& settings,
                           CefRefPtr<CefDictionaryValue>& extra_info,
                           bool* no_javascript_access) {
  CEF_REQUIRE_UI_THREAD();
  // SECURITY: aucune nouvelle fenêtre n'est créée (les onglets arrivent à
  // l'étape 2). Un lien "nouvel onglet" cliqué par l'utilisateur s'ouvre dans
  // la vue actuelle, seulement s'il pointe vers une adresse http(s).
  // Les pop-ups ouvertes par un script sans clic sont bloquées.
  if (user_gesture && IsAllowedWebUrl(target_url.ToString())) {
    browser->GetMainFrame()->LoadURL(target_url);
  }
  return true;  // true = annuler la création de la pop-up.
}

void Client::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  // Une seule vue pour l'instant : sa fermeture termine l'application.
  CefQuitMessageLoop();
}

}  // namespace gotthard
