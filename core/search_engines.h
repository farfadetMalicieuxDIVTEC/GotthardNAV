#pragma once

#include <span>
#include <string>
#include <string_view>

// Moteurs de recherche proposés dans la barre d'adresse.
// Code C++ pur (sans CEF) : testé par tests/address_input_test.cc.

namespace gotthard {

struct SearchEngine {
  std::string_view id;        // identifiant stable, enregistré dans les réglages
  std::string_view name;      // nom affiché
  std::string_view url_prefix;  // la requête encodée est ajoutée à la fin
};

// Jamais Google par défaut (voir CLAUDE.md).
inline constexpr std::string_view kDefaultSearchEngineId = "duckduckgo";

// Liste fixe, toutes en https. Pas de moteur personnalisé pour l'instant.
std::span<const SearchEngine> SearchEngines();

// Retourne le moteur correspondant à id, ou nullptr s'il est inconnu.
const SearchEngine* FindSearchEngine(std::string_view id);

// Retourne le moteur par défaut (jamais nullptr).
const SearchEngine& DefaultSearchEngine();

// Encode un texte UTF-8 pour un paramètre d'URL : lettres, chiffres et - . _ ~
// restent tels quels, l'espace devient '+', le reste devient %XX.
std::string EncodeQueryComponent(std::string_view text);

// URL de recherche complète pour ce moteur et ce texte.
std::string BuildSearchUrl(const SearchEngine& engine, std::string_view query);

}  // namespace gotthard
