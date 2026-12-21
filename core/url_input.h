#pragma once

#include <optional>
#include <string>

namespace gotthard {

// Transforme le texte tapé dans la barre d'adresse en URL à charger.
//
// SECURITY: seuls les schémas http et https sont acceptés. Tout le reste
// (file:, javascript:, data:, chrome:, devtools:, about:, ...) est refusé.
// Un texte sans schéma (ex. "example.ch") devient "https://example.ch".
//
// Retourne std::nullopt si l'adresse est refusée ou invalide.
std::optional<std::string> NormalizeAddressInput(const std::string& input);

// SECURITY: vrai uniquement pour une URL http(s) complète et valide.
// À utiliser avant toute navigation déclenchée depuis le core (le core a plus
// de droits qu'une page web : il pourrait ouvrir file:// par exemple).
bool IsAllowedWebUrl(const std::string& url);

}  // namespace gotthard
