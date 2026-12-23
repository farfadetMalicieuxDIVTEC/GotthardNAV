#include "core/app.h"

#include "include/wrapper/cef_helpers.h"

#include "core/dom_snapshot.h"
#include "core/main_window.h"
#include "core/page_closer.h"
#include "core/settings.h"
#include "core/ui_resources.h"
#include "core/ui_router.h"

namespace gotthard {

namespace {

// Page de démarrage : vide, pour ne faire aucun appel réseau au lancement.
constexpr char kStartUrl[] = "about:blank";

}  // namespace

void App::OnBeforeCommandLineProcessing(
    const CefString& process_type,
    CefRefPtr<CefCommandLine> command_line) {
  // Uniquement pour le processus principal (process_type vide).
  if (!process_type.empty()) {
    return;
  }
  // SECURITY: aucune extension. Sans cela, Chromium charge les extensions
  // déclarées pour Chrome dans le registre Windows
  // (HKCU/HKLM\Software\Google\Chrome\Extensions).
  command_line->AppendSwitch("disable-extensions");

  // SECURITY: zéro appel réseau non demandé par l'utilisateur.
  // Sans ces options, Chromium contacte des serveurs Google dès le démarrage
  // (mises à jour de composants, services d'arrière-plan...).
  // Conséquence à connaître : les listes de révocation de certificats
  // (CRLSet) et les listes Safe Browsing ne sont plus mises à jour.
  command_line->AppendSwitch("disable-background-networking");
  command_line->AppendSwitch("disable-component-update");
  command_line->AppendSwitch("disable-domain-reliability");
  command_line->AppendSwitch("no-pings");  // pas de <a ping> (suivi de clics)
}

void App::OnRegisterCustomSchemes(CefRawPtr<CefSchemeRegistrar> registrar) {
  RegisterUiScheme(registrar);
}

void App::OnContextInitialized() {
  CEF_REQUIRE_UI_THREAD();
  RegisterUiSchemeHandler();
  LoadSettings();
  MainWindow::Create(kStartUrl);
}

void App::OnWebKitInitialized() {
  renderer_router_ = CefMessageRouterRendererSide::Create(MakeUiRouterConfig());
}

void App::OnContextCreated(CefRefPtr<CefBrowser> browser,
                           CefRefPtr<CefFrame> frame,
                           CefRefPtr<CefV8Context> context) {
  // SECURITY: la fonction gotthardQuery n'est injectée que dans le cadre
  // principal des pages gotthard://ui/. Une page web ne la voit jamais
  // (et le core vérifie de toute façon l'origine de chaque message).
  if (renderer_router_ && frame->IsMain() &&
      IsUiUrl(frame->GetURL().ToString())) {
    renderer_router_->OnContextCreated(browser, frame, context);
  }
}

void App::OnContextReleased(CefRefPtr<CefBrowser> browser,
                            CefRefPtr<CefFrame> frame,
                            CefRefPtr<CefV8Context> context) {
  if (renderer_router_) {
    renderer_router_->OnContextReleased(browser, frame, context);
  }
}

bool App::OnProcessMessageReceived(CefRefPtr<CefBrowser> browser,
                                   CefRefPtr<CefFrame> frame,
                                   CefProcessId source_process,
                                   CefRefPtr<CefProcessMessage> message) {
  // Demandes du core sur la page de cet onglet : copie pour le mode lecture,
  // état avant de la fermer.
  if (HandleDomSnapshotRequest(frame, source_process, message) ||
      HandlePageStateRequest(frame, source_process, message)) {
    return true;
  }
  return renderer_router_ && renderer_router_->OnProcessMessageReceived(
                                 browser, frame, source_process, message);
}

}  // namespace gotthard
