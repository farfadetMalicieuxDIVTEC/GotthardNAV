#pragma once

#include "include/cef_preference.h"

namespace gotthard {

// Préférences internes de Chromium imposées par gotthard pour qu'aucun serveur
// ne soit contacté sans que l'utilisateur le demande. Mesures et explications :
// docs/0005-aucune-connexion-au-demarrage.md

// Valeurs par défaut. À appeler depuis OnRegisterCustomPreferences().
void RegisterPrivacyDefaults(cef_preferences_type_t type,
                             CefRawPtr<CefPreferenceRegistrar> registrar);

// À appeler au démarrage, avant d'ouvrir le premier onglet. Thread UI.
void ApplyPrivacyPrefs();

// Remet le DNS chiffré, coupé au démarrage par ApplyPrivacyPrefs(). À appeler
// avant d'ouvrir une page web ; sans effet après la première fois. Thread UI.
void EnableSecureDns();

}  // namespace gotthard
