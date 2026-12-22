#include "core/url_input.h"

#include <algorithm>
#include <cctype>

#include "include/cef_parser.h"

namespace gotthard {

namespace {

// Taille maximale d'une URL (limite usuelle des navigateurs).
constexpr size_t kMaxUrlLength = 2 * 1024 * 1024;

std::string ToLower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return s;
}

}  // namespace

std::optional<std::string> NormalizeWebUrl(const std::string& url) {
  if (url.empty() || url.size() > kMaxUrlLength) {
    return std::nullopt;
  }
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

bool IsAllowedWebUrl(const std::string& url) {
  return NormalizeWebUrl(url).has_value();
}

std::string RemoveCredentials(const std::string& url) {
  CefURLParts parts;
  if (url.empty() || !CefParseURL(url, parts)) {
    return url;
  }
  CefString username(&parts.username);
  CefString password(&parts.password);
  if (username.empty() && password.empty()) {
    return url;
  }
  username.clear();
  password.clear();
  CefString(&parts.spec).clear();  // Sinon CefCreateURL() la reprend telle quelle.
  CefString result;
  CefCreateURL(parts, result);  // En cas d'échec : aucune adresse.
  return result.ToString();
}

}  // namespace gotthard
