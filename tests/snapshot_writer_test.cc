// Tests du mode lecture : nettoyage de la page copiée.
//
// Pas de framework de test (aucune dépendance) : chaque échec est affiché et
// le programme retourne 1 si au moins un test échoue.
// Lancer : ctest --test-dir build   (ou build\gotthard_snapshot_tests.exe)

#include <cstdio>
#include <string>

#include "core/snapshot_writer.h"

namespace {

using gotthard::SnapshotWriter;

constexpr size_t kNoLimit = 1 << 20;

int g_failures = 0;
int g_checks = 0;

void Check(bool condition, const char* what) {
  ++g_checks;
  if (!condition) {
    ++g_failures;
    std::printf("ÉCHEC : %s\n", what);
  }
}

void ExpectEqual(const std::string& actual, const std::string& expected) {
  ++g_checks;
  if (actual != expected) {
    ++g_failures;
    std::printf("ÉCHEC\n  attendu : %s\n  obtenu  : %s\n", expected.c_str(),
                actual.c_str());
  }
}

// HTML écrit pour un élément qui contient le texte « x ».
std::string Element(const std::string& tag,
                    const SnapshotWriter::Attributes& attributes = {}) {
  SnapshotWriter writer(kNoLimit);
  if (writer.StartElement(tag, attributes)) {
    writer.Text("x");
    writer.EndElement();
  }
  return writer.html();
}

// HTML écrit pour une balise <style> avec ce contenu.
std::string Style(const std::string& css) {
  SnapshotWriter writer(kNoLimit);
  writer.StartElement("style", {});
  writer.Text(css);
  writer.EndElement();
  return writer.html();
}

void TestStructure() {
  SnapshotWriter writer(kNoLimit);
  Check(writer.StartElement("HTML", {}), "le contenu de <html> est copié");
  Check(writer.StartElement("BODY", {{"class", "page"}}), "celui de <body> aussi");
  Check(writer.StartElement("p", {}), "celui de <p> aussi");
  writer.Text("Bonjour ");
  Check(!writer.StartElement("br", {}), "<br> n'a pas de contenu");
  Check(writer.StartElement("a", {{"href", "https://example.ch/"}}), "celui de <a> aussi");
  writer.Text("le Gothard");
  writer.EndElement();
  writer.EndElement();
  writer.EndElement();
  writer.EndElement();
  ExpectEqual(writer.html(),
              "<html><body class=\"page\"><p>Bonjour <br>"
              "<a href=\"https://example.ch/\">le Gothard</a></p></body></html>");
  Check(!writer.too_large(), "la copie tient dans la limite");

  writer.EndElement();  // Un appel de trop ne fait rien.
  Check(writer.html().ends_with("</body></html>"), "EndElement() en trop ignoré");
}

void TestEscaping() {
  // SECURITY: du texte ne doit jamais redevenir une balise.
  SnapshotWriter writer(kNoLimit);
  writer.StartElement("p", {});
  writer.Text("<script>alert(1)</script> & \"fin\"");
  writer.EndElement();
  ExpectEqual(writer.html(),
              "<p>&lt;script&gt;alert(1)&lt;/script&gt; &amp; &quot;fin&quot;</p>");

  ExpectEqual(Element("a", {{"href", "/x?a=1&b=2\"><script>"}}),
              "<a href=\"/x?a=1&amp;b=2&quot;&gt;&lt;script&gt;\">x</a>");
  ExpectEqual(Element("p", {{"class", "é \xF0\x9F\x8F\x94"}}),
              "<p class=\"é \xF0\x9F\x8F\x94\">x</p>");
}

void TestDroppedElements() {
  // SECURITY: jetés avec leur contenu, quelle que soit la casse.
  for (const char* tag :
       {"script", "SCRIPT", "Script", "noscript", "template", "iframe", "IFRAME",
        "frame", "frameset", "noframes", "fencedframe", "object", "embed",
        "applet", "noembed", "svg", "canvas", "video", "audio", "source",
        "track", "link", "meta", "base"}) {
    ExpectEqual(Element(tag, {{"src", "https://example.ch/"}}), "");
  }
}

void TestAttributes() {
  // SECURITY: liste blanche, tout le reste est jeté.
  ExpectEqual(Element("div", {{"class", "c"}, {"id", "i"}, {"style", "color:red"},
                              {"hidden", ""}}),
              "<div class=\"c\" hidden=\"\" id=\"i\" style=\"color:red\">x</div>");
  ExpectEqual(Element("div", {{"onclick", "vol()"}, {"ONLOAD", "vol()"},
                              {"srcdoc", "<script>"}, {"nonce", "secret"},
                              {"data-jeton", "secret"}, {"src", "https://example.ch/"},
                              {"x\" onload=\"vol()", "1"}}),
              "<div>x</div>");
  ExpectEqual(Element("a", {{"href", "/suite"}, {"ping", "/suivi"}, {"target", "_blank"}}),
              "<a href=\"/suite\">x</a>");
  ExpectEqual(Element("div", {{"href", "/suite"}, {"alt", "a"}, {"value", "v"}}),
              "<div>x</div>");
  ExpectEqual(Element("img", {{"alt", "Un lac"}, {"src", "https://example.ch/a.png"},
                              {"onerror", "vol()"}}),
              "<img alt=\"Un lac\">");
}

void TestForms() {
  // SECURITY: rien de ce que l'utilisateur a tapé.
  for (const char* type : {"password", "PASSWORD", "text", "email", "tel", "hidden", "number", ""}) {
    const std::string kind(type);
    ExpectEqual(Element("input", {{"type", kind}, {"value", "secret"}}),
                "<input type=\"" + kind + "\">");
  }
  ExpectEqual(Element("input", {{"value", "secret"}, {"placeholder", "Nom"}}),
              "<input placeholder=\"Nom\">");
  ExpectEqual(Element("textarea", {{"class", "c"}}), "<textarea class=\"c\"></textarea>");

  // Le texte d'un bouton est gardé.
  ExpectEqual(Element("input", {{"type", "submit"}, {"value", "Envoyer"}}),
              "<input type=\"submit\" value=\"Envoyer\">");
  ExpectEqual(Element("input", {{"type", "Button"}, {"value", "OK"}}),
              "<input type=\"Button\" value=\"OK\">");
}

void TestStrangeNames() {
  // Éléments personnalisés : gardés. Noms illisibles pour le moteur : seul
  // leur contenu est gardé.
  ExpectEqual(Element("mon-article"), "<mon-article>x</mon-article>");
  ExpectEqual(Element("ns:p_2"), "<ns:p_2>x</ns:p_2>");
  for (const char* tag : {"", "2p", "-p", "p.x", "p x", "p>", "p/onload", "p\"", "émoji", "p\n"}) {
    ExpectEqual(Element(tag, {{"class", "c"}}), "x");
  }
}

void TestStyles() {
  // Le CSS est gardé tel quel (« > » n'y est pas remplacé).
  ExpectEqual(Style("ul > li { color: red }"), "<style>ul > li { color: red }</style>");

  // SECURITY: une feuille ne peut pas se terminer trop tôt pour glisser du
  // HTML dans la copie.
  ExpectEqual(Style("a{}</style><p>faux"), "<style></style>");
  ExpectEqual(Style("a{}</STYLE ><p>faux"), "<style></style>");

  // « </style » coupé en deux textes, et élément ajouté dans une feuille.
  SnapshotWriter writer(kNoLimit);
  writer.StartElement("style", {});
  writer.Text("a{}</sty");
  Check(!writer.StartElement("p", {}), "pas d'élément dans <style>");
  writer.Text("le><p>faux");
  writer.EndElement();
  writer.StartElement("p", {});
  writer.Text("a > b");
  writer.EndElement();
  ExpectEqual(writer.html(), "<style></style><p>a &gt; b</p>");
}

void TestSizeLimit() {
  const std::string expected = "<p>&lt;&amp;</p>";
  for (size_t max_size = 0; max_size <= expected.size(); ++max_size) {
    SnapshotWriter writer(max_size);
    if (writer.StartElement("p", {})) {
      writer.Text("<&");
      writer.EndElement();
    }
    const bool fits = max_size == expected.size();
    Check(writer.too_large() == !fits, "limite de taille exacte");
    ExpectEqual(writer.html(), fits ? expected : "");
  }

  // Une fois la limite dépassée (ici dans <style>), plus rien n'est écrit.
  SnapshotWriter writer(20);
  writer.StartElement("style", {});
  writer.Text(std::string(1000, 'x'));
  writer.EndElement();
  Check(!writer.StartElement("p", {}), "copie abandonnée");
  writer.Text("x");
  writer.EndElement();
  Check(writer.too_large() && writer.html().empty(), "copie abandonnée et vidée");
}

}  // namespace

int main() {
  TestStructure();
  TestEscaping();
  TestDroppedElements();
  TestAttributes();
  TestForms();
  TestStrangeNames();
  TestStyles();
  TestSizeLimit();
  std::printf("%d vérifications, %d échec(s)\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
