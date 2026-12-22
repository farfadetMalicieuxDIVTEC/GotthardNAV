#pragma once

#include <optional>
#include <string>

namespace gotthard {

// SECURITY: fait analyser l'URL par CEF (même analyseur que Chromium) et
// vérifie le schéma sur le résultat, pas sur le texte brut. Seuls http et
// https avec un hôte sont acceptés.
//
// Retourne l'URL normalisée, ou std::nullopt si elle est refusée.
// Le tri « adresse ou recherche » est fait avant, par ClassifyAddressInput()
// (address_input.h).
std::optional<std::string> NormalizeWebUrl(const std::string& url);

// SECURITY: vrai uniquement pour une URL http(s) complète et valide.
// À utiliser avant toute navigation déclenchée depuis le core (le core a plus
// de droits qu'une page web : il pourrait ouvrir file:// par exemple).
bool IsAllowedWebUrl(const std::string& url);

// SECURITY: adresse sans nom d'utilisateur ni mot de passe. À utiliser pour
// toute adresse affichée, et pour la vue sûre qui n'envoie aucun identifiant.
// « http://www.banque.ch@pirate.ch/ » est une page de pirate.ch : montrer le
// début de cette adresse tromperait l'utilisateur.
std::string RemoveCredentials(const std::string& url);

}  // namespace gotthard
