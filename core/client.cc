#include "core/client.h"

#include <string>

#include "include/base/cef_callback.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/wrapper/cef_helpers.h"

#include "core/url_input.h"

namespace gotthard {

namespace {

void OpenInNewTab(CefRefPtr<TabManager> tab_manager,
                  const std::string& url,
                  bool activate) {
  tab_manager->CreateTab(url, activate);
}

}  // namespace

Client::Client(CefRefPtr<TabManager> tab_manager) : tab_manager_(tab_manager) {}

void Client::OnAddressChange(CefRefPtr<CefBrowser> browser,
                             CefRefPtr<CefFrame> frame,
                             const CefString& url) {
  CEF_REQUIRE_UI_THREAD();
  if (frame->IsMain()) {
    tab_manager_->OnAddressChanged(browser, url.ToString());
  }
}

void Client::OnTitleChange(CefRefPtr<CefBrowser> browser,
                           const CefString& title) {
  CEF_REQUIRE_UI_THREAD();
  tab_manager_->OnTitleChanged(browser, title.ToString());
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
  // SECURITY: aucune fenêtre pop-up n'est jamais créée. Un lien ouvert dans
  // un nouvel onglet par un clic de l'utilisateur (target=_blank, clic du
  // milieu) devient un onglet gotthard, seulement vers une adresse http(s).
  // Les pop-ups ouvertes par un script sans clic sont bloquées.
  if (user_gesture && IsAllowedWebUrl(target_url.ToString())) {
    // Clic du milieu : en arrière-plan. Sinon : au premier plan.
    const bool activate = target_disposition != CEF_WOD_NEW_BACKGROUND_TAB;
    // Création après la fin de ce callback, pas pendant.
    CefPostTask(TID_UI, base::BindOnce(&OpenInNewTab, tab_manager_,
                                       target_url.ToString(), activate));
  }
  return true;  // true = annuler la création de la pop-up.
}

void Client::OnAfterCreated(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  tab_manager_->OnBrowserCreated(browser);
}

bool Client::DoClose(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  return tab_manager_->OnDoClose(browser);
}

void Client::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  tab_manager_->OnBrowserClosed(browser);
}

}  // namespace gotthard
