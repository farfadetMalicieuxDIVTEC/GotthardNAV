#include "core/app.h"

#include "include/wrapper/cef_helpers.h"

#include "core/client.h"
#include "core/main_window.h"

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

void App::OnContextInitialized() {
  CEF_REQUIRE_UI_THREAD();
  MainWindow::Create(new Client(), kStartUrl);
}

}  // namespace gotthard
