#pragma once

#include <string>
#include <string_view>

// Réglages de l'utilisateur, chiffrés sur le disque.
// Voir docs/0002-reglages-chiffres.md.
//
// SECURITY: fichier %LOCALAPPDATA%\gotthard\Profile\settings.dat, chiffré avec
// DPAPI (Windows) : seul le même utilisateur Windows peut le déchiffrer.
// À n'utiliser que sur le thread UI de CEF.

namespace gotthard {

struct Settings {
  std::string search_engine;  // identifiant d'un moteur de search_engines.h
};

// Charge les réglages au démarrage. Un fichier absent, illisible ou corrompu
// donne les réglages par défaut (sans écraser le fichier).
void LoadSettings();

// Réglages actuels (en mémoire).
const Settings& CurrentSettings();

// Change le moteur de recherche et enregistre. Retourne false si l'identifiant
// est inconnu (rien n'est changé) ou si l'enregistrement échoue (le choix
// reste actif jusqu'à la fermeture).
bool SetSearchEngine(std::string_view id);

}  // namespace gotthard
