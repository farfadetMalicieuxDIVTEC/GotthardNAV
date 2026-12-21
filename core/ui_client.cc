#include "core/ui_client.h"

#include "include/wrapper/cef_helpers.h"

#include "core/lifetime.h"
#include "core/ui_resources.h"
#include "core/ui_router.h"

namespace gotthard {

UiClient::UiClient(CefRefPtr<TabManager> tab_manager, UiBridgeDelegate* delegate)
    : router_(CefMessageRouterBrowserSide::Create(MakeUiRouterConfig())),
      bridge_(std::make_unique<UiBridge>(tab_manager, delegate)) {
  router_->AddHandler(bridge_.get(), false);
  // SECURITY: seuls les navigateurs de ce client reçoivent gotthard://ui/.
  AddUiClient(this);
}

UiClient::~UiClient() {
  RemoveUiClient(this);
  router_->RemoveHandler(bridge_.get());
}

bool UiClient::OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                        CefRefPtr<CefFrame> frame,
                                        CefProcessId source_process,
                                        CefRefPtr<CefProcessMessage> message) {
  CEF_REQUIRE_UI_THREAD();
  return router_->OnProcessMessageReceived(browser, frame, source_process,
                                           message);
}

bool UiClient::OnBeforePopup(CefRefPtr<CefBrowser> browser,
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
  return true;  // SECURITY: jamais de pop-up depuis l'interface.
}

void UiClient::OnAfterCreated(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  lifetime::OnBrowserCreated();
}

void UiClient::OnBeforeClose(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  router_->OnBeforeClose(browser);
  lifetime::OnBrowserClosed();
}

bool UiClient::OnBeforeBrowse(CefRefPtr<CefBrowser> browser,
                              CefRefPtr<CefFrame> frame,
                              CefRefPtr<CefRequest> request,
                              bool user_gesture,
                              bool is_redirect) {
  CEF_REQUIRE_UI_THREAD();
  // SECURITY: une vue de l'interface ne quitte jamais gotthard://ui/.
  if (!IsUiUrl(request->GetURL().ToString())) {
    return true;  // true = navigation annulée.
  }
  router_->OnBeforeBrowse(browser, frame);
  return false;
}

void UiClient::OnRenderProcessTerminated(CefRefPtr<CefBrowser> browser,
                                         TerminationStatus status,
                                         int error_code,
                                         const CefString& error_string) {
  CEF_REQUIRE_UI_THREAD();
  router_->OnRenderProcessTerminated(browser);
}

void UiClient::OnBeforeContextMenu(CefRefPtr<CefBrowser> browser,
                                   CefRefPtr<CefFrame> frame,
                                   CefRefPtr<CefContextMenuParams> params,
                                   CefRefPtr<CefMenuModel> model) {
  // Pas de menu (ni « Afficher la source », ni « Inspecter »).
  model->Clear();
}

bool UiClient::OnDragEnter(CefRefPtr<CefBrowser> browser,
                           CefRefPtr<CefDragData> dragData,
                           DragOperationsMask mask) {
  // SECURITY: déposer un lien sur l'interface ne doit rien faire.
  return true;  // true = glisser-déposer refusé.
}

}  // namespace gotthard
