#include "core/url_input.h"

#include <algorithm>
#include <cctype>

#include "include/cef_parser.h"

namespace gotthard {

namespace {

// Taille maximale acceptée dans la barre d'adresse (limite usuelle des navigateurs).
constexpr size_t kMaxInputLength = 2 * 1024 * 1024;

bool IsSpace(unsigned char c) {
  return std::isspace(c) != 0;
}

std::string Trim(const std::string& s) {
  auto begin = std::find_if_not(s.begin(), s.end(), IsSpace);
  auto end = std::find_if_not(s.rbegin(), s.rend(), IsSpace).base();
  return begin < end ? std::string(begin, end) : std::string();
}

std::string ToLower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

// Vrai si le texte commence par "schema:" (ex. "javascript:", "file:").
// "localhost:8080" n'est pas un schéma : ce qui suit ":" est un numéro de port.
bool StartsWithScheme(const std::string& s) {
  if (s.empty() || !std::isalpha(static_cast<unsigned char>(s[0]))) {
    return false;
  }
  size_t i = 1;
  while (i < s.size()) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (std::isalnum(c) || c == '+' || c == '-' || c == '.') {
      ++i;
      continue;
    }
    break;
  }
  if (i >= s.size() || s[i] != ':') {
    return false;
  }
  // "hote:1234" ou "hote:1234/chemin" -> c'est un port, pas un schéma.
  size_t j = i + 1;
  while (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j]))) {
    ++j;
  }
  bool is_port = j > i + 1 && (j == s.size() || s[j] == '/');
  return !is_port;
}

// SECURITY: on fait analyser l'URL par CEF (même analyseur que Chromium)
// et on vérifie le schéma sur le résultat, pas sur le texte brut.
// Retourne l'URL normalisée si c'est une URL http(s) avec un hôte.
std::optional<std::string> ParseWebUrl(const std::string& url) {
  CefURLParts parts;
  if (!CefParseURL(url, parts)) {
    return std::nullopt;
  }
  const std::string scheme = ToLower(CefString(&parts.scheme).ToString());
  if (scheme != "http" && scheme != "https") {
    return std::nullopt;
  }
  if (CefString(&parts.host).empty()) {
    return std::nullopt;
  }
  return CefString(&parts.spec).ToString();
}

}  // namespace

std::optional<std::string> NormalizeAddressInput(const std::string& input) {
  if (input.size() > kMaxInputLength) {
    return std::nullopt;
  }
  std::string text = Trim(input);
  if (text.empty()) {
    return std::nullopt;
  }
  // Pas de caractères de contrôle ni d'espaces au milieu d'une adresse.
  // (La recherche depuis la barre d'adresse arrive à l'étape 4.)
  for (unsigned char c : text) {
    if (c < 0x20 || c == 0x7f || c == ' ') {
      return std::nullopt;
    }
  }

  if (!StartsWithScheme(text)) {
    text = "https://" + text;
  }
  return ParseWebUrl(text);
}

bool IsAllowedWebUrl(const std::string& url) {
  return url.size() <= kMaxInputLength && ParseWebUrl(url).has_value();
}

}  // namespace gotthard
