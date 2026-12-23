#pragma once

#include <optional>
#include <vector>

#include "include/cef_browser.h"
#include "include/cef_frame.h"
#include "include/cef_process_message.h"

// Ferme une page cachée derrière la vue sûre, pour libérer sa mémoire (voir
// docs/0005-vue-cachee.md).
//
// Juste avant, le core demande à chaque cadre de la page si l'utilisateur l'a
// rempli (la page est alors gardée), et l'endroit à retrouver au retour.

namespace gotthard {

// État d'un cadre de la page (le cadre principal, ou une <iframe>).
struct PageState {
  int id = 0;              // Numéro donné à la demande.
  bool filled_in = false;  // L'utilisateur a rempli un champ, coché une case...
  int scroll_x = 0;        // Position de défilement (pixels CSS).
  int scroll_y = 0;
};

// --- Processus principal ---

// Demande son état à chaque cadre de la page, même en pause. Une page bloquée
// ne répond pas : prévoir un délai maximal.
void RequestPageState(CefRefPtr<CefBrowser> browser, int id);

// SECURITY: la réponse vient du processus d'une page web : traitée comme
// hostile. std::nullopt si ce n'est pas une réponse bien formée.
std::optional<PageState> ParsePageStateReply(CefRefPtr<CefFrame> frame,
                                             CefProcessId source_process,
                                             CefRefPtr<CefProcessMessage> message);

// Ferme la page en arrêtant son processus. L'onglet, son adresse et son
// historique restent : il suffit de recharger. Retourne false, sans rien faire,
// si cela gênerait un des `other_tabs`.
bool ClosePage(CefRefPtr<CefBrowser> browser,
               const std::vector<CefRefPtr<CefBrowser>>& other_tabs);

// Remet au même endroit une page fermée, qui commence à se recharger.
void RestoreScroll(CefRefPtr<CefFrame> frame, const PageState& state);

// --- Processus de rendu ---

// Traite une demande du core. Retourne false si le message n'en est pas une.
bool HandlePageStateRequest(CefRefPtr<CefFrame> frame,
                            CefProcessId source_process,
                            CefRefPtr<CefProcessMessage> message);

}  // namespace gotthard
