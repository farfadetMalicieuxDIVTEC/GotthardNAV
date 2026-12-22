#include "core/snapshot_writer.h"

#include <algorithm>
#include <span>
#include <utility>

namespace gotthard {

namespace {

// Éléments jetés avec tout leur contenu.
constexpr std::string_view kDroppedElements[] = {
    // Code, et texte de remplacement (invisible quand JavaScript est actif).
    "script", "noscript", "template",
    // Cadres et modules externes.
    "iframe", "frame", "frameset", "noframes", "fencedframe", "object",
    "embed", "applet", "noembed",
    // Dessins et médias : le moteur ne les affiche pas.
    "svg", "canvas", "video", "audio", "source", "track",
    // Adresses de ressources externes : le moteur n'en charge aucune.
    "link", "meta", "base",
};

// Éléments sans contenu ni balise de fin (comme is_void() dans html.rs).
constexpr std::string_view kVoidElements[] = {
    "area", "br", "col", "hr", "img", "input", "param", "wbr",
};

bool Contains(std::span<const std::string_view> list, std::string_view value) {
  return std::find(list.begin(), list.end(), value) != list.end();
}

char ToLowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string ToLowerAscii(std::string_view text) {
  std::string out(text);
  std::transform(out.begin(), out.end(), out.begin(),
                 [](char c) { return ToLowerAscii(c); });
  return out;
}

// Nom que le moteur sait relire (voir is_name_byte() dans html.rs). Un script
// peut créer des éléments aux noms étranges.
bool IsValidTag(std::string_view tag) {
  const auto is_letter = [](char c) { return c >= 'a' && c <= 'z'; };
  return !tag.empty() && is_letter(tag.front()) &&
         std::all_of(tag.begin(), tag.end(), [&](char c) {
           return is_letter(c) || (c >= '0' && c <= '9') || c == '-' ||
                  c == '_' || c == ':';
         });
}

// <input> dont la valeur est le texte d'un bouton, et non une saisie.
bool IsButton(const SnapshotWriter::Attributes& attributes) {
  const auto type = attributes.find("type");
  if (type == attributes.end()) {
    return false;
  }
  const std::string name = ToLowerAscii(type->second);
  return name == "submit" || name == "button" || name == "reset";
}

// SECURITY: liste blanche des attributs, ceux que le moteur utilise. Si le
// moteur apprend à en utiliser un nouveau, l'ajouter ici.
bool IsKeptAttribute(std::string_view tag, std::string_view name,
                     const SnapshotWriter::Attributes& attributes) {
  if (name == "class" || name == "id" || name == "style" || name == "hidden") {
    return true;
  }
  if (tag == "a") {
    return name == "href";
  }
  if (tag == "img") {
    return name == "alt";
  }
  if (tag == "input") {
    return name == "type" || name == "placeholder" ||
           (name == "value" && IsButton(attributes));
  }
  return false;
}

}  // namespace

SnapshotWriter::SnapshotWriter(size_t max_size) : max_size_(max_size) {}

bool SnapshotWriter::StartElement(std::string_view tag,
                                  const Attributes& attributes) {
  const std::string name = ToLowerAscii(tag);
  // Dans une balise <style>, seul le texte compte.
  if (too_large_ || style_start_ || Contains(kDroppedElements, name)) {
    return false;
  }
  if (!IsValidTag(name)) {
    open_tags_.emplace_back();  // Balise non écrite, mais contenu gardé.
    return true;
  }

  Append("<");
  Append(name);
  for (const auto& [attribute, value] : attributes) {
    if (IsKeptAttribute(name, attribute, attributes)) {
      Append(" ");
      Append(attribute);
      Append("=\"");
      AppendEscaped(value);
      Append("\"");
    }
  }
  Append(">");

  if (too_large_ || Contains(kVoidElements, name)) {
    return false;
  }
  if (name == "textarea") {
    Append("</textarea>");  // SECURITY: jamais le texte tapé.
    return false;
  }
  if (name == "style") {
    style_start_ = html_.size();
  }
  open_tags_.push_back(name);
  return true;
}

void SnapshotWriter::EndElement() {
  if (too_large_ || open_tags_.empty()) {
    return;
  }
  const std::string tag = std::move(open_tags_.back());
  open_tags_.pop_back();

  if (style_start_) {
    // Un script peut écrire « </style> » dans une feuille de style, ce qui la
    // terminerait trop tôt à la relecture : elle est alors vidée.
    if (ToLowerAscii(std::string_view(html_).substr(*style_start_))
            .find("</style") != std::string::npos) {
      html_.resize(*style_start_);
    }
    style_start_.reset();
  }
  if (!tag.empty()) {
    Append("</");
    Append(tag);
    Append(">");
  }
}

void SnapshotWriter::Text(std::string_view text) {
  if (style_start_) {
    Append(text);  // CSS : les entités (&lt;...) n'y existent pas.
  } else {
    AppendEscaped(text);
  }
}

void SnapshotWriter::Append(std::string_view text) {
  if (too_large_) {
    return;
  }
  if (text.size() > max_size_ - html_.size()) {
    too_large_ = true;
    html_.clear();
    style_start_.reset();
    return;
  }
  html_.append(text);
}

// SECURITY: le texte de la page ne peut jamais redevenir une balise.
void SnapshotWriter::AppendEscaped(std::string_view text) {
  size_t start = 0;
  for (size_t i = 0; i < text.size() && !too_large_; ++i) {
    std::string_view entity;
    switch (text[i]) {
      case '&': entity = "&amp;"; break;
      case '<': entity = "&lt;"; break;
      case '>': entity = "&gt;"; break;
      case '"': entity = "&quot;"; break;
      default: continue;
    }
    Append(text.substr(start, i - start));
    Append(entity);
    start = i + 1;
  }
  Append(text.substr(start));
}

}  // namespace gotthard
