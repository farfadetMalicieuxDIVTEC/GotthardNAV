#pragma once

#include <optional>
#include <string>

#include "include/cef_frame.h"
#include "include/cef_process_message.h"

// Mode lecture : copie de la page affichée par la vue normale.
//
// Le core envoie une demande au processus de rendu de l'onglet. Celui-ci lit
// la page telle qu'elle est à l'écran (après JavaScript) sans exécuter de
// code, la nettoie (snapshot_writer.h) et répond avec du HTML.
// Voir docs/0004-mode-lecture.md.

namespace gotthard {

enum class SnapshotStatus {
  kOk = 0,
  kTooLarge = 1,
  kUnavailable = 2,  // Pas une page web (ex. page d'erreur de Chromium).
};

struct DomSnapshot {
  int id = 0;  // Numéro donné à la demande.
  SnapshotStatus status = SnapshotStatus::kUnavailable;
  std::string html;  // Vide sauf si status vaut kOk.
};

// --- Processus principal ---

// Demande une copie de la page affichée par ce cadre (le cadre principal d'un
// onglet). La réponse peut ne jamais arriver (page bloquée, onglet planté) :
// l'appelant doit prévoir un délai maximal.
void RequestDomSnapshot(CefRefPtr<CefFrame> frame, int id);

// SECURITY: la réponse vient du processus d'une page web, elle est donc
// traitée comme hostile. Retourne std::nullopt si ce n'est pas une réponse
// bien formée, venant d'un cadre principal, dans la limite de taille.
std::optional<DomSnapshot> ParseDomSnapshotReply(
    CefRefPtr<CefFrame> frame,
    CefProcessId source_process,
    CefRefPtr<CefProcessMessage> message);

// --- Processus de rendu ---

// Traite une demande du core. Retourne false si le message n'en est pas une.
bool HandleDomSnapshotRequest(CefRefPtr<CefFrame> frame,
                              CefProcessId source_process,
                              CefRefPtr<CefProcessMessage> message);

}  // namespace gotthard
