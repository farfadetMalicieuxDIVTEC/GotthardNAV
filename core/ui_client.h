#pragma once

#include <memory>

#include "include/base/cef_callback.h"
#include "include/cef_client.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/wrapper/cef_helpers.h"
#include "include/wrapper/cef_message_router.h"

#include "core/tab_manager.h"
#include "core/ui_bridge.h"

namespace gotthard {

// Client des vues de l'interface (barre du haut, palette).
//
// SECURITY: ces vues sont privilégiées (elles pilotent le navigateur). Elles
// sont verrouillées : impossible de quitter gotthard://ui/, pas de pop-up,
// pas de menu contextuel, pas de glisser-déposer.
class UiClient : public CefClient,
                 public CefLifeSpanHandler,
                 public CefRequestHandler,
                 public CefContextMenuHandler,
                 public CefDragHandler {
 public:
  UiClient(CefRefPtr<TabManager> tab_manager, UiBridgeDelegate* delegate);
  ~UiClient() override;

  UiBridge* bridge() { return bridge_.get(); }

  // CefClient
  CefRefPtr<CefLifeSpanHandler> GetLifeSpanHandler() override { return this; }
  CefRefPtr<CefRequestHandler> GetRequestHandler() override { return this; }
  CefRefPtr<CefContextMenuHandler> GetContextMenuHandler() override {
    return this;
  }
  CefRefPtr<CefDragHandler> GetDragHandler() override { return this; }
  bool OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                CefRefPtr<CefFrame> frame,
                                CefProcessId source_process,
                                CefRefPtr<CefProcessMessage> message) override;

  // CefLifeSpanHandler
  bool OnBeforePopup(CefRefPtr<CefBrowser> browser,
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
                     bool* no_javascript_access) override;
  void OnAfterCreated(CefRefPtr<CefBrowser> browser) override;
  void OnBeforeClose(CefRefPtr<CefBrowser> browser) override;

  // CefRequestHandler
  bool OnBeforeBrowse(CefRefPtr<CefBrowser> browser,
                      CefRefPtr<CefFrame> frame,
                      CefRefPtr<CefRequest> request,
                      bool user_gesture,
                      bool is_redirect) override;
  void OnRenderProcessTerminated(CefRefPtr<CefBrowser> browser,
                                 TerminationStatus status,
                                 int error_code,
                                 const CefString& error_string) override;

  // CefContextMenuHandler
  void OnBeforeContextMenu(CefRefPtr<CefBrowser> browser,
                           CefRefPtr<CefFrame> frame,
                           CefRefPtr<CefContextMenuParams> params,
                           CefRefPtr<CefMenuModel> model) override;

  // CefDragHandler
  bool OnDragEnter(CefRefPtr<CefBrowser> browser,
                   CefRefPtr<CefDragData> dragData,
                   DragOperationsMask mask) override;

 private:
  CefRefPtr<CefMessageRouterBrowserSide> router_;
  std::unique_ptr<UiBridge> bridge_;

  // Toujours détruit sur le thread UI (exigé par router_) : à la fermeture, la
  // dernière référence peut être lâchée par le thread IO de CEF.
  IMPLEMENT_REFCOUNTING_DELETE_ON_UIT(UiClient);
};

}  // namespace gotthard
