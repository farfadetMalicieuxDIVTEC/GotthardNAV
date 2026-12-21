// Tests de la barre d'adresse : adresse, recherche ou refus ?
// Et construction des URLs de recherche.
//
// Pas de framework de test (aucune dépendance) : chaque EXPECT affiche
// l'échec et le programme retourne 1 si au moins un test échoue.
// Lancer : ctest --test-dir build   (ou build\gotthard_tests.exe)

#include <cstdio>
#include <string>

#include "core/address_input.h"
#include "core/search_engines.h"

namespace {

using gotthard::AddressKind;
using gotthard::ClassifyAddressInput;

int g_failures = 0;
int g_checks = 0;

const char* KindName(AddressKind kind) {
  switch (kind) {
    case AddressKind::kUrl:
      return "URL";
    case AddressKind::kSearch:
      return "RECHERCHE";
    case AddressKind::kRefused:
      return "REFUS";
  }
  return "?";
}

void Expect(const std::string& input, AddressKind kind, const std::string& value) {
  ++g_checks;
  const gotthard::AddressInput result = ClassifyAddressInput(input);
  if (result.kind != kind || result.value != value) {
    ++g_failures;
    std::printf("ÉCHEC « %s »\n  attendu : %s « %s »\n  obtenu  : %s « %s »\n",
                input.c_str(), KindName(kind), value.c_str(),
                KindName(result.kind), result.value.c_str());
  }
}

void ExpectUrl(const std::string& input, const std::string& url) {
  Expect(input, AddressKind::kUrl, url);
}

void ExpectSearch(const std::string& input, const std::string& query) {
  Expect(input, AddressKind::kSearch, query);
}

void ExpectRefused(const std::string& input) {
  Expect(input, AddressKind::kRefused, "");
}

void ExpectEqual(const std::string& actual, const std::string& expected) {
  ++g_checks;
  if (actual != expected) {
    ++g_failures;
    std::printf("ÉCHEC\n  attendu : %s\n  obtenu  : %s\n", expected.c_str(),
                actual.c_str());
  }
}

void TestAddresses() {
  // Adresses avec schéma http(s) : gardées telles quelles.
  ExpectUrl("https://example.ch", "https://example.ch");
  ExpectUrl("http://example.ch/page?x=1", "http://example.ch/page?x=1");
  ExpectUrl("HTTPS://EXAMPLE.CH", "HTTPS://EXAMPLE.CH");
  ExpectUrl("  https://example.ch  ", "https://example.ch");

  // Noms de domaine sans schéma : https:// ajouté.
  ExpectUrl("example.ch", "https://example.ch");
  ExpectUrl("www.admin.ch", "https://www.admin.ch");
  ExpectUrl("fr.wikipedia.org/wiki/Gothard", "https://fr.wikipedia.org/wiki/Gothard");
  ExpectUrl("example.ch:8443/x", "https://example.ch:8443/x");
  ExpectUrl("example.ch?q=1", "https://example.ch?q=1");
  ExpectUrl("example.ch#haut", "https://example.ch#haut");
  ExpectUrl("xn--zrich-kva.ch", "https://xn--zrich-kva.ch");
  ExpectUrl("zürich.ch", "https://zürich.ch");
  ExpectUrl("example.xn--p1ai", "https://example.xn--p1ai");
  ExpectUrl("my-site.co.uk", "https://my-site.co.uk");

  // Machines locales et IP : http://.
  ExpectUrl("localhost", "http://localhost");
  ExpectUrl("localhost:8080", "http://localhost:8080");
  ExpectUrl("LOCALHOST:3000/api", "http://LOCALHOST:3000/api");
  ExpectUrl("192.168.1.1", "http://192.168.1.1");
  ExpectUrl("127.0.0.1:8765/", "http://127.0.0.1:8765/");
  ExpectUrl("[::1]", "http://[::1]");
  ExpectUrl("[::1]:8080/x", "http://[::1]:8080/x");
}

void TestSearches() {
  ExpectSearch("chats siamois", "chats siamois");
  ExpectSearch("  chats   siamois  ", "chats   siamois");
  ExpectSearch("gotthard", "gotthard");
  ExpectSearch("météo", "météo");
  ExpectSearch("c++", "c++");
  ExpectSearch("1+1", "1+1");
  ExpectSearch("3.14", "3.14");            // extension en chiffres : pas un domaine
  ExpectSearch("example.c", "example.c");  // extension d'une lettre
  ExpectSearch("fichier.txt bonjour", "fichier.txt bonjour");
  ExpectSearch("example.ch est-il sûr", "example.ch est-il sûr");
  ExpectSearch("moi@example.ch", "moi@example.ch");  // e-mail
  ExpectSearch("user:pass@example.ch", "user:pass@example.ch");
  ExpectSearch("example.ch:99999", "example.ch:99999");  // port invalide
  ExpectSearch("example.ch:0", "example.ch:0");
  ExpectSearch("[::1", "[::1");
  ExpectSearch("256.1.1.1", "256.1.1.1");
  ExpectSearch("-example.ch", "-example.ch");
  ExpectSearch("example..ch", "example..ch");
  ExpectSearch("re: votre message", "re: votre message");
  ExpectSearch("note:important", "note:important");  // schéma inconnu

  // « ? » force la recherche.
  ExpectSearch("? example.ch", "example.ch");
  ExpectSearch("?https://example.ch", "https://example.ch");
  ExpectSearch("?file:///C:/", "file:///C:/");  // texte cherché, jamais ouvert
}

void TestRefused() {
  // SECURITY: schémas dangereux, jamais ouverts ni transformés en recherche.
  ExpectRefused("file:///C:/");
  ExpectRefused("FILE:///C:/Windows");
  ExpectRefused("javascript:alert(1)");
  ExpectRefused("JavaScript:alert(1)");
  ExpectRefused("  javascript:alert(1)");
  ExpectRefused("javascript:alert('a b')");
  ExpectRefused("vbscript:msgbox");
  ExpectRefused("data:text/html,<script>alert(1)</script>");
  ExpectRefused("blob:https://example.ch/uuid");
  ExpectRefused("filesystem:https://example.ch/x");
  ExpectRefused("about:blank");
  ExpectRefused("chrome://settings");
  ExpectRefused("chrome-extension://abc/x");
  ExpectRefused("devtools://devtools");
  ExpectRefused("view-source:https://example.ch");
  ExpectRefused("gotthard://ui/toolbar.html");
  ExpectRefused("ftp://example.ch");

  // Saisies vides ou invalides.
  ExpectRefused("");
  ExpectRefused("   ");
  ExpectRefused("?");
  ExpectRefused("?   ");
  ExpectRefused(std::string("exa\x01mple.ch"));
  ExpectRefused(std::string("exa") + '\0' + "mple.ch");
  ExpectRefused(std::string("abc\x7f"));
  ExpectRefused(std::string(2 * 1024 * 1024 + 1, 'a'));
}

void TestSearchUrls() {
  using gotthard::BuildSearchUrl;
  using gotthard::EncodeQueryComponent;
  using gotthard::FindSearchEngine;

  ExpectEqual(EncodeQueryComponent("chats siamois"), "chats+siamois");
  ExpectEqual(EncodeQueryComponent("c++"), "c%2B%2B");
  ExpectEqual(EncodeQueryComponent("a&b=c#d"), "a%26b%3Dc%23d");
  ExpectEqual(EncodeQueryComponent("météo"), "m%C3%A9t%C3%A9o");
  ExpectEqual(EncodeQueryComponent("-._~"), "-._~");
  ExpectEqual(EncodeQueryComponent("100%"), "100%25");
  ExpectEqual(EncodeQueryComponent("<script>"), "%3Cscript%3E");

  ++g_checks;
  if (gotthard::DefaultSearchEngine().id != "duckduckgo" ||
      FindSearchEngine("google") != nullptr || FindSearchEngine("") != nullptr) {
    ++g_failures;
    std::printf("ÉCHEC moteur par défaut / moteurs inconnus\n");
  }

  ExpectEqual(BuildSearchUrl(gotthard::DefaultSearchEngine(), "chats siamois"),
              "https://duckduckgo.com/?q=chats+siamois");
  ExpectEqual(BuildSearchUrl(*FindSearchEngine("swisscows"), "zürich"),
              "https://swisscows.com/web?query=z%C3%BCrich");

  // SECURITY: tous les moteurs sont en https.
  for (const gotthard::SearchEngine& engine : gotthard::SearchEngines()) {
    ++g_checks;
    if (engine.url_prefix.substr(0, 8) != "https://") {
      ++g_failures;
      std::printf("ÉCHEC moteur non https : %.*s\n",
                  static_cast<int>(engine.id.size()), engine.id.data());
    }
  }
}

}  // namespace

int main() {
  TestAddresses();
  TestSearches();
  TestRefused();
  TestSearchUrls();
  std::printf("%d vérifications, %d échec(s)\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
