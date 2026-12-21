// Point d'entrée Windows.
//
// SECURITY: gotthard utilise le « bootstrap » de CEF pour la sandbox.
// gotthard.exe est en réalité bootstrap.exe (fourni et signé par CEF) renommé :
// il met en place la sandbox Chromium, puis charge gotthard.dll (ce code) et
// appelle RunWinMain(). Le même exécutable sert pour tous les processus
// (principal, rendu, GPU...) ; les sous-processus sont isolés par la sandbox.

#include <windows.h>

#include <string>

#include "include/cef_app.h"
#include "include/cef_sandbox_win.h"

#include "core/app.h"
#include "core/paths.h"

// Appelée par bootstrap.exe (voir cef_sandbox_win.h).
int RunWinMain(HINSTANCE hInstance,
               LPWSTR lpCmdLine,
               int nCmdShow,
               void* sandbox_info,
               cef_version_info_t* version_info) {
  CefMainArgs main_args(hInstance);

  // Même objet App dans tous les processus : le schéma gotthard:// doit être
  // déclaré partout, et le canal de l'interface vit dans le processus de rendu.
  CefRefPtr<gotthard::App> app(new gotthard::App());

  // Les sous-processus (rendu, GPU, ...) s'arrêtent ici.
  const int exit_code = CefExecuteProcess(main_args, app.get(), sandbox_info);
  if (exit_code >= 0) {
    return exit_code;
  }

  CefSettings settings;

  // SECURITY: les options de ligne de commande Chromium sont ignorées pour le
  // processus principal (ex. --remote-debugging-port, --disable-web-security).
  // Personne ne peut affaiblir le navigateur via un simple raccourci modifié.
  settings.command_line_args_disabled = true;

  // SECURITY: pas de port de débogage distant.
  settings.remote_debugging_port = 0;

  // Les cookies de session ne sont pas conservés entre deux lancements.
  settings.persist_session_cookies = false;

  // Profil et journal dans le dossier de l'utilisateur, jamais à côté de l'exe.
  // En cas d'échec (chaîne vide), CEF utilise un profil temporaire en mémoire
  // et rien n'est écrit sur le disque.
  const std::wstring profile_dir = gotthard::GetProfileDirectory();
  if (!profile_dir.empty()) {
    CefString(&settings.root_cache_path) = profile_dir;
    CefString(&settings.cache_path) = profile_dir;
    CefString(&settings.log_file) = profile_dir + L"\\gotthard.log";
  }
  settings.log_severity = LOGSEVERITY_WARNING;

  if (!CefInitialize(main_args, settings, app.get(), sandbox_info)) {
    return CefGetExitCode();
  }

  // Boucle de messages jusqu'à CefQuitMessageLoop() (fermeture de la fenêtre).
  CefRunMessageLoop();
  CefShutdown();
  return 0;
}
