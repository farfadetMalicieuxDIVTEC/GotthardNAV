#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Écrit la copie d'une page pour le mode lecture : du HTML simple, sans
// script, que le safe-engine sait relire. Le parcours de la page est fait par
// dom_snapshot.cc.
// Code C++ pur (sans CEF) pour pouvoir être testé seul : voir
// tests/snapshot_writer_test.cc.

namespace gotthard {

// SECURITY: tri appliqué à chaque élément de la page.
// - Jetés avec leur contenu : scripts, cadres, modules externes, médias.
// - Attributs : liste blanche de ceux que le moteur utilise. Donc ni onclick,
//   ni srcdoc, ni données cachées du site.
// - Champs de formulaire : jamais leur contenu (mot de passe, carte
//   bancaire...). Certains sites recopient dans la page ce qui est tapé.
// Ce tri a lieu dans le processus qui affiche la page, qu'un site pourrait
// avoir piraté : la garantie finale reste le moteur, qui n'a pas de
// JavaScript et tourne dans sa sandbox.
class SnapshotWriter {
 public:
  using Attributes = std::map<std::string, std::string>;

  // `max_size` : taille maximale de la copie, en octets.
  explicit SnapshotWriter(size_t max_size);

  // Écrit un élément (nom et attributs en UTF-8). Retourne true s'il faut
  // ensuite copier son contenu, puis appeler EndElement(). Retourne false si
  // l'élément est jeté ou déjà complet : son contenu ne doit pas être copié.
  bool StartElement(std::string_view tag, const Attributes& attributes);
  // Ferme le dernier élément ouvert.
  void EndElement();
  void Text(std::string_view text);

  // true dès que la copie dépasse `max_size` : elle est alors abandonnée.
  bool too_large() const { return too_large_; }
  const std::string& html() const { return html_; }

 private:
  void Append(std::string_view text);
  void AppendEscaped(std::string_view text);

  size_t max_size_;
  bool too_large_ = false;
  std::string html_;
  // Éléments ouverts. Nom vide : balise non écrite, contenu gardé.
  std::vector<std::string> open_tags_;
  // Début du contenu de la balise <style> en cours, s'il y en a une.
  std::optional<size_t> style_start_;
};

}  // namespace gotthard
