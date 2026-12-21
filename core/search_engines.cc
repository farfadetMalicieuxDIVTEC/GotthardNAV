#include "core/search_engines.h"

#include <array>

namespace gotthard {

namespace {

constexpr std::array<SearchEngine, 6> kSearchEngines = {{
    {"duckduckgo", "DuckDuckGo", "https://duckduckgo.com/?q="},
    {"startpage", "Startpage", "https://www.startpage.com/do/search?query="},
    {"swisscows", "Swisscows", "https://swisscows.com/web?query="},
    {"brave", "Brave Search", "https://search.brave.com/search?q="},
    {"qwant", "Qwant", "https://www.qwant.com/?q="},
    {"mojeek", "Mojeek", "https://www.mojeek.com/search?q="},
}};

bool IsUnreserved(unsigned char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_' || c == '~';
}

}  // namespace

std::span<const SearchEngine> SearchEngines() {
  return kSearchEngines;
}

const SearchEngine* FindSearchEngine(std::string_view id) {
  for (const SearchEngine& engine : kSearchEngines) {
    if (engine.id == id) {
      return &engine;
    }
  }
  return nullptr;
}

const SearchEngine& DefaultSearchEngine() {
  return *FindSearchEngine(kDefaultSearchEngineId);
}

std::string EncodeQueryComponent(std::string_view text) {
  static constexpr char kHex[] = "0123456789ABCDEF";
  std::string out;
  out.reserve(text.size() * 3);
  for (char ch : text) {
    const unsigned char c = static_cast<unsigned char>(ch);
    if (IsUnreserved(c)) {
      out.push_back(ch);
    } else if (c == ' ') {
      out.push_back('+');
    } else {
      out.push_back('%');
      out.push_back(kHex[c >> 4]);
      out.push_back(kHex[c & 0x0F]);
    }
  }
  return out;
}

std::string BuildSearchUrl(const SearchEngine& engine, std::string_view query) {
  std::string url(engine.url_prefix);
  url += EncodeQueryComponent(query);
  return url;
}

}  // namespace gotthard
