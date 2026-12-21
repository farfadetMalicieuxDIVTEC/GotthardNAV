#pragma once

#include <string>

// Analyse de ce que l'utilisateur tape dans la barre d'adresse.
// Code C++ pur (sans CEF) pour pouvoir être testé seul : voir
// tests/address_input_test.cc.

namespace gotthard {

enum class AddressKind {
  kUrl,      // value = URL complète avec schéma (http:// ou https://)
  kSearch,   // value = texte à rechercher
  kRefused,  // value vide
};

struct AddressInput {
  AddressKind kind = AddressKind::kRefused;
  std::string value;
};

// Décide si la saisie est une adresse, une recherche, ou doit être refusée.
//
// SECURITY: un schéma dangereux (file:, javascript:, data:, chrome:, ...)
// est toujours refusé, jamais transformé en recherche. Seuls http et https
// sont acceptés comme adresses. Le résultat kUrl doit encore être validé par
// NormalizeWebUrl() (url_input.h) avant d'être chargé.
AddressInput ClassifyAddressInput(const std::string& input);

}  // namespace gotthard
