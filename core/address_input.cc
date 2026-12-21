#include "core/address_input.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <string_view>
#include <vector>

namespace gotthard {

namespace {

// Taille maximale acceptée dans la barre d'adresse (limite usuelle).
constexpr size_t kMaxInputLength = 2 * 1024 * 1024;

// SECURITY: schémas refusés explicitement (comparaison sans casse).
constexpr std::array<std::string_view, 16> kRefusedSchemes = {
    "javascript", "vbscript", "data",     "file",
    "filesystem", "blob",     "about",    "chrome",
    "chrome-untrusted", "chrome-extension", "devtools", "view-source",
    "gotthard",   "cef",      "ftp",      "jar"};

bool IsAsciiSpace(unsigned char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' ||
         c == '\v';
}

bool IsAsciiAlpha(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool IsAsciiDigit(unsigned char c) {
  return c >= '0' && c <= '9';
}

std::string ToLowerAscii(std::string_view s) {
  std::string out(s);
  for (char& c : out) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
  return out;
}

std::string Trim(const std::string& s) {
  size_t begin = 0;
  size_t end = s.size();
  while (begin < end && IsAsciiSpace(static_cast<unsigned char>(s[begin]))) {
    ++begin;
  }
  while (end > begin && IsAsciiSpace(static_cast<unsigned char>(s[end - 1]))) {
    --end;
  }
  return s.substr(begin, end - begin);
}

bool ContainsSpace(std::string_view s) {
  return std::any_of(s.begin(), s.end(), [](char c) {
    return IsAsciiSpace(static_cast<unsigned char>(c));
  });
}

bool ContainsControl(std::string_view s) {
  return std::any_of(s.begin(), s.end(), [](char c) {
    const unsigned char u = static_cast<unsigned char>(c);
    return (u < 0x20 && !IsAsciiSpace(u)) || u == 0x7f;
  });
}

// Si le texte commence par "schema:", retourne le schéma (en minuscules).
// "localhost:8080" n'a pas de schéma : ce qui suit ":" est un port.
std::string LeadingScheme(std::string_view s) {
  if (s.empty() || !IsAsciiAlpha(static_cast<unsigned char>(s[0]))) {
    return std::string();
  }
  size_t i = 1;
  while (i < s.size()) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (IsAsciiAlpha(c) || IsAsciiDigit(c) || c == '+' || c == '-' || c == '.') {
      ++i;
    } else {
      break;
    }
  }
  if (i >= s.size() || s[i] != ':') {
    return std::string();
  }
  size_t j = i + 1;
  while (j < s.size() && IsAsciiDigit(static_cast<unsigned char>(s[j]))) {
    ++j;
  }
  const bool is_port = j > i + 1 && (j == s.size() || s[j] == '/' ||
                                     s[j] == '?' || s[j] == '#');
  return is_port ? std::string() : ToLowerAscii(s.substr(0, i));
}

std::vector<std::string_view> Split(std::string_view s, char separator) {
  std::vector<std::string_view> parts;
  size_t start = 0;
  while (true) {
    const size_t pos = s.find(separator, start);
    if (pos == std::string_view::npos) {
      parts.push_back(s.substr(start));
      return parts;
    }
    parts.push_back(s.substr(start, pos - start));
    start = pos + 1;
  }
}

bool IsIpv4(std::string_view host) {
  const std::vector<std::string_view> parts = Split(host, '.');
  if (parts.size() != 4) {
    return false;
  }
  for (std::string_view part : parts) {
    if (part.empty() || part.size() > 3) {
      return false;
    }
    int value = 0;
    for (char c : part) {
      if (!IsAsciiDigit(static_cast<unsigned char>(c))) {
        return false;
      }
      value = value * 10 + (c - '0');
    }
    if (value > 255) {
      return false;
    }
  }
  return true;
}

// Nom de domaine plausible : au moins un point, des étiquettes non vides,
// et une extension (dernière étiquette) faite de lettres (ou internationale).
bool IsDomainName(std::string_view host) {
  const std::vector<std::string_view> labels = Split(host, '.');
  if (labels.size() < 2) {
    return false;
  }
  for (std::string_view label : labels) {
    if (label.empty() || label.size() > 63 || label.front() == '-' ||
        label.back() == '-') {
      return false;
    }
    for (char c : label) {
      const unsigned char u = static_cast<unsigned char>(c);
      const bool ok = IsAsciiAlpha(u) || IsAsciiDigit(u) || u == '-' || u >= 0x80;
      if (!ok) {
        return false;
      }
    }
  }
  const std::string tld = ToLowerAscii(labels.back());
  if (tld.rfind("xn--", 0) == 0) {
    return true;  // Extension internationale encodée (punycode).
  }
  if (tld.size() < 2) {
    return false;
  }
  return std::all_of(tld.begin(), tld.end(), [](char c) {
    const unsigned char u = static_cast<unsigned char>(c);
    return IsAsciiAlpha(u) || u >= 0x80;
  });
}

bool IsValidPort(std::string_view port) {
  if (port.empty() || port.size() > 5) {
    return false;
  }
  int value = 0;
  for (char c : port) {
    if (!IsAsciiDigit(static_cast<unsigned char>(c))) {
      return false;
    }
    value = value * 10 + (c - '0');
  }
  return value >= 1 && value <= 65535;
}

AddressInput Refused() {
  return AddressInput{AddressKind::kRefused, std::string()};
}

AddressInput Search(const std::string& text) {
  return text.empty() ? Refused() : AddressInput{AddressKind::kSearch, text};
}

}  // namespace

AddressInput ClassifyAddressInput(const std::string& input) {
  if (input.size() > kMaxInputLength) {
    return Refused();
  }
  const std::string text = Trim(input);
  if (text.empty() || ContainsControl(text)) {
    return Refused();
  }

  // "? texte" : recherche forcée, même si le texte ressemble à une adresse.
  if (text[0] == '?') {
    return Search(Trim(text.substr(1)));
  }

  // Schéma explicite.
  const std::string scheme = LeadingScheme(text);
  if (scheme == "http" || scheme == "https") {
    return AddressInput{AddressKind::kUrl, text};
  }
  if (!scheme.empty() &&
      std::find(kRefusedSchemes.begin(), kRefusedSchemes.end(), scheme) !=
          kRefusedSchemes.end()) {
    return Refused();
  }

  // Un espace : c'est une phrase, donc une recherche.
  if (ContainsSpace(text)) {
    return Search(text);
  }

  // Sinon, ressemble-t-il à un nom d'hôte (avec port et chemin éventuels) ?
  const size_t host_end = text.find_first_of("/?#");
  const std::string_view authority =
      std::string_view(text).substr(0, host_end);
  if (authority.empty() || authority.find('@') != std::string_view::npos) {
    return Search(text);  // ex. une adresse e-mail.
  }

  std::string_view host = authority;
  std::string_view port;
  if (host.front() == '[') {
    // Adresse IPv6 entre crochets, ex. [::1]:8080
    const size_t close = host.find(']');
    if (close == std::string_view::npos) {
      return Search(text);
    }
    port = host.substr(close + 1);
    if (!port.empty() && (port.front() != ':' || !IsValidPort(port.substr(1)))) {
      return Search(text);
    }
    return AddressInput{AddressKind::kUrl, "http://" + text};
  }
  const size_t colon = host.rfind(':');
  if (colon != std::string_view::npos) {
    port = host.substr(colon + 1);
    host = host.substr(0, colon);
    if (!IsValidPort(port)) {
      return Search(text);
    }
  }

  // Machines locales et adresses IP : souvent sans certificat (routeur,
  // serveur de développement), donc http://.
  if (ToLowerAscii(host) == "localhost" || IsIpv4(host)) {
    return AddressInput{AddressKind::kUrl, "http://" + text};
  }
  if (IsDomainName(host)) {
    return AddressInput{AddressKind::kUrl, "https://" + text};
  }
  return Search(text);
}

}  // namespace gotthard
