#include "core/client.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>

#include "include/base/cef_callback.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/wrapper/cef_helpers.h"

#include "core/dom_snapshot.h"
#include "core/lifetime.h"
#include "core/page_closer.h"
#include "core/ui_resources.h"
#include "core/url_input.h"

namespace gotthard {

namespace {

void OpenInNewTab(CefRefPtr<TabManager> tab_manager,
                  const std::string& url,
                  bool activate) {
  tab_manager->CreateTab(url, activate);
}

// Ouvre dans un nouvel onglet un lien de la page.
// SECURITY: seulement après un geste de l'utilisateur, et seulement vers une
// adresse http(s). Un script seul n'ouvre jamais d'onglet.
void OpenLinkInNewTab(CefRefPtr<TabManager> tab_manager,
                      const std::string& url,
                      cef_window_open_disposition_t disposition,
                      bool user_gesture) {
  if (!user_gesture || !IsAllowedWebUrl(url)) {
    return;
  }
  // Clic du milieu ou Ctrl+clic : en arrière-plan. Sinon : au premier plan.
  const bool activate = disposition != CEF_WOD_NEW_BACKGROUND_TAB;
  // Création après la fin du callback en cours, pas pendant.
  CefPostTask(TID_UI,
              base::BindOnce(&OpenInNewTab, tab_manager, url, activate));
}

// L'utilisateur modifie-t-il le texte d'un champ ? Les raccourcis (Ctrl+Maj+S)
// et les déplacements ne comptent pas.
bool IsTyping(const CefKeyboardInputEvent& event,
              const CefInputEventContext& context) {
  if (!context.focus_on_editable_field) {
    return false;
  }
  if (event.type == CEF_KEY_EVENT_CHAR) {
    // Un caractère. Avec Ctrl, c'est un code de contrôle, inférieur à l'espace.
    return event.text[0] >= u' ' && !event.is_system_key;
  }
  if (event.type != CEF_KEY_EVENT_RAWKEYDOWN) {
    return false;
  }
  switch (event.windows_key_code) {
    case VK_BACK:
    case VK_DELETE:
    case VK_INSERT:
    case VK_PROCESSKEY:  // clavier chinois, japonais...
    case VK_LWIN:        // Windows+H : dictée, Windows+. : émojis
    case VK_RWIN:
      return true;
    case 'V':
      return (event.modifiers & EVENTFLAG_CONTROL_DOWN) != 0;  // coller
    default:
      return false;
  }
}

}  // namespace

Client::Client(CefRefPtr<TabManager> tab_manager) : tab_manager_(tab_manager) {}

bool Client::OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                      CefRefPtr<CefFrame> frame,
                                      CefProcessId source_process,
                                      CefRefPtr<CefProcessMessage> message) {
  CEF_REQUIRE_UI_THREAD();
  // SECURITY: seuls messages acceptés d'un onglet web : la copie de sa page pour
  // le mode lecture, et son état avant de la fermer. L'adresse est celle que
  // connaît le core, jamais une adresse fournie par la page.
  if (const auto snapshot = ParseDomSnapshotReply(frame, source_process, message)) {
    tab_manager_->OnSnapshotReceived(browser, frame->GetURL().ToString(),
                                     *snapshot);
    return true;
  }
  if (const auto state = ParsePageStateReply(frame, source_process, message)) {
    tab_manager_->OnPageStateReceived(browser, frame->IsMain(), *state);
    return true;
  }
  return false;
}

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

void Client::OnLoadingStateChange(CefRefPtr<CefBrowser> browser,
                                  bool isLoading,
                                  bool canGoBack,
                                  bool canGoForward) {
  CEF_REQUIRE_UI_THREAD();
  tab_manager_->OnLoadingChanged(browser, isLoading);
}

void Client::OnLoadStart(CefRefPtr<CefBrowser> browser,
                         CefRefPtr<CefFrame> frame,
                         TransitionType transition_type) {
  CEF_REQUIRE_UI_THREAD();
  tab_manager_->OnDocumentStarted(browser, frame,
                                  (transition_type & TT_FORWARD_BACK_FLAG) != 0);
}

void Client::OnLoadError(CefRefPtr<CefBrowser> browser,
                         CefRefPtr<CefFrame> frame,
                         ErrorCode error_code,
                         const CefString& error_text,
                         const CefString& failed_url) {
  CEF_REQUIRE_UI_THREAD();
  if (!frame->IsMain()) {
    return;
  }
  // CEF n'appelle pas OnAddressChange() quand il affiche une page d'erreur.
  // SECURITY: on montre l'adresse de la page réellement à l'écran, jamais
  // failed_url : après un téléchargement ou une navigation annulée, c'est
  // encore la page précédente.
  CefRefPtr<CefFrame> main_frame = browser->GetMainFrame();
  const std::string url = main_frame ? main_frame->GetURL().ToString() : "";
  if (!url.empty()) {  // vide : cet onglet n'a encore rien affiché
    tab_manager_->OnAddressChanged(browser, url);
  }
}

bool Client::OnBeforePopup(CefRefPtr<CefBrowser> browser,
                           CefRefPtr<CefFrame> frame,
                           int popup_id,
                           const CefString& target_url,
                           const CefString& target_frame_name,
                           CefLifeSpanHandler::WindowOpenDisposition target_disposition,
                           bool user_gesture,
                           const CefPopupFeatures& popupFeatures,
                           CefWindowInfo& windowInfo,
                           CefRefPtr<CefClient>& client,
                           CefBrowserSettings& settings,
                           CefRefPtr<CefDictionaryValue>& extra_info,
                           bool* no_javascript_access) {
  CEF_REQUIRE_UI_THREAD();
  // SECURITY: aucune fenêtre pop-up n'est jamais créée. Un clic sur un lien
  // target=_blank ouvre un onglet gotthard à la place.
  OpenLinkInNewTab(tab_manager_, target_url.ToString(), target_disposition,
                   user_gesture);
  return true;  // true = annuler la création de la pop-up.
}

bool Client::OnOpenURLFromTab(CefRefPtr<CefBrowser> browser,
                              CefRefPtr<CefFrame> frame,
                              const CefString& target_url,
                              CefRequestHandler::WindowOpenDisposition target_disposition,
                              bool user_gesture) {
  CEF_REQUIRE_UI_THREAD();
  if (target_disposition == CEF_WOD_CURRENT_TAB) {
    return false;  // Navigation normale, dans cet onglet.
  }
  // Clic du milieu, Ctrl+clic ou Maj+clic sur un lien.
  OpenLinkInNewTab(tab_manager_, target_url.ToString(), target_disposition,
                   user_gesture);
  return true;  // true = cet onglet garde sa page.
}

bool Client::OnBeforeBrowse(CefRefPtr<CefBrowser> browser,
                            CefRefPtr<CefFrame> frame,
                            CefRefPtr<CefRequest> request,
                            bool user_gesture,
                            bool is_redirect) {
  CEF_REQUIRE_UI_THREAD();
  // SECURITY: un onglet web ne peut jamais afficher une page de l'interface
  // (gotthard://), même via un lien, une redirection ou un cadre.
  const std::string url = request->GetURL().ToString();
  const std::string prefix = std::string(kUiScheme) + ":";
  if (url.size() >= prefix.size() &&
      std::equal(prefix.begin(), prefix.end(), url.begin(),
                 [](char a, char b) {
                   return std::tolower(static_cast<unsigned char>(a)) ==
                          std::tolower(static_cast<unsigned char>(b));
                 })) {
    return true;  // true = navigation annulée.
  }
  return false;
}

void Client::OnRenderProcessTerminated(CefRefPtr<CefBrowser> browser,
                                       TerminationStatus status,
                                       int error_code,
                                       const CefString& error_string) {
  CEF_REQUIRE_UI_THREAD();
  tab_manager_->OnPageGone(browser);
}

bool Client::OnPreKeyboardEvent(CefRefPtr<CefBrowser> browser,
                                const CefKeyboardInputEvent& event,
                                const CefInputEventContext& context,
                                bool* is_keyboard_shortcut) {
  CEF_REQUIRE_UI_THREAD();
  if (IsTyping(event, context)) {
    tab_manager_->OnUserTyped(browser);
  }
  return false;  // false = la page reçoit la touche normalement.
}

void Client::OnAfterCreated(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  lifetime::OnBrowserCreated();
  tab_manager_->OnBrowserCreated(browser);
}

bool Client::DoClose(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  return tab_manager_->OnDoClose(browser);
}

void Client::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  tab_manager_->OnBrowserClosed(browser);
  lifetime::OnBrowserClosed();
}

}  // namespace gotthard
