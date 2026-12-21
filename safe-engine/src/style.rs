//! Calcul du style de chaque élément : feuille par défaut (comme un
//! navigateur), règles de la page, puis attribut style="".

use std::collections::HashMap;

use crate::css::{self, Color, Declaration, Rule};
use crate::html::{Document, NodeId, NodeKind, ROOT};

/// Taille de police minimale et maximale (pixels CSS). SECURITY: une taille
/// énorme ferait dessiner des lettres gigantesques (mémoire, temps).
pub const MIN_FONT_SIZE: f32 = 4.0;
pub const MAX_FONT_SIZE: f32 = 160.0;

#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Display {
    None,
    Block,
    Inline,
    ListItem,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Align {
    Left,
    Center,
    Right,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Width {
    Auto,
    Px(f32),
    Percent(f32),
}

#[derive(Debug, Clone)]
pub struct Style {
    pub display: Display,
    // Propriétés héritées.
    pub color: Color,
    pub font_size: f32,
    pub bold: bool,
    pub underline: bool,
    pub align: Align,
    pub line_height: f32, // multiple de la taille de police
    pub pre: bool,
    pub list_marker: bool,
    // Propriétés non héritées.
    pub background: Option<Color>,
    pub margin: [f32; 4], // haut, droite, bas, gauche
    pub margin_auto: [bool; 2], // gauche, droite
    pub padding: [f32; 4],
    pub width: Width,
    pub max_width: Width,
}

impl Style {
    fn root() -> Style {
        Style {
            display: Display::Block,
            color: [0, 0, 0, 255],
            font_size: 16.0,
            bold: false,
            underline: false,
            align: Align::Left,
            line_height: 1.4,
            pre: false,
            list_marker: true,
            background: None,
            margin: [0.0; 4],
            margin_auto: [false; 2],
            padding: [0.0; 4],
            width: Width::Auto,
            max_width: Width::Auto,
        }
    }

    /// Style d'un enfant avant ses propres règles : seules les propriétés
    /// héritées sont conservées.
    fn inherit(&self) -> Style {
        Style {
            display: Display::Inline,
            background: None,
            margin: [0.0; 4],
            margin_auto: [false; 2],
            padding: [0.0; 4],
            width: Width::Auto,
            max_width: Width::Auto,
            ..self.clone()
        }
    }
}

/// Style de départ (racine du document).
pub fn root_style() -> Style {
    Style::root()
}

fn default_display(tag: &str) -> Display {
    match tag {
        // Jamais affichés (dont tout ce qui exécuterait du code ou chargerait
        // une ressource). <noscript> est affiché : il n'y a pas de JavaScript.
        "head" | "script" | "style" | "title" | "meta" | "link" | "base" | "template" | "svg"
        | "math" | "iframe" | "frame" | "frameset" | "object" | "embed" | "applet" | "canvas"
        | "video" | "audio" | "source" | "track" | "param" | "map" | "area" | "select"
        | "option" | "datalist" | "noembed" | "dialog" => Display::None,
        "html" | "body" | "div" | "p" | "h1" | "h2" | "h3" | "h4" | "h5" | "h6" | "ul" | "ol"
        | "dl" | "dt" | "dd" | "section" | "article" | "header" | "footer" | "nav" | "main"
        | "aside" | "address" | "blockquote" | "pre" | "figure" | "figcaption" | "form"
        | "fieldset" | "legend" | "details" | "summary" | "hr" | "center" | "table" | "caption"
        | "thead" | "tbody" | "tfoot" | "tr" | "hgroup" | "menu" | "noscript" => Display::Block,
        "li" => Display::ListItem,
        _ => Display::Inline,
    }
}

/// Feuille de style par défaut (proche de celle des navigateurs).
fn apply_defaults(tag: &str, style: &mut Style, parent_font_size: f32) {
    style.display = default_display(tag);
    let em = |factor: f32| factor * parent_font_size;
    let heading = |style: &mut Style, size: f32, margin: f32| {
        style.font_size = em(size);
        style.bold = true;
        style.margin[0] = margin * style.font_size;
        style.margin[2] = margin * style.font_size;
    };
    match tag {
        "body" => style.margin = [8.0; 4],
        "h1" => heading(style, 2.0, 0.67),
        "h2" => heading(style, 1.5, 0.83),
        "h3" => heading(style, 1.17, 1.0),
        "h4" => heading(style, 1.0, 1.33),
        "h5" => heading(style, 0.83, 1.67),
        "h6" => heading(style, 0.67, 2.33),
        "p" | "dl" | "pre" => {
            style.margin[0] = em(1.0);
            style.margin[2] = em(1.0);
            style.pre = tag == "pre";
        }
        "ul" | "ol" | "menu" => {
            style.margin[0] = em(1.0);
            style.margin[2] = em(1.0);
            style.padding[3] = 40.0;
        }
        "blockquote" | "figure" => style.margin = [em(1.0), 40.0, em(1.0), 40.0],
        "dd" => style.margin[3] = 40.0,
        "hr" => style.margin = [8.0, 0.0, 8.0, 0.0],
        "center" => style.align = Align::Center,
        "a" => {
            style.color = [6, 69, 173, 255];
            style.underline = true;
        }
        "b" | "strong" | "th" | "dt" | "summary" | "legend" => style.bold = true,
        "u" | "ins" => style.underline = true,
        "small" | "sub" | "sup" => style.font_size = em(0.83),
        "big" => style.font_size = em(1.2),
        "textarea" => style.pre = true,
        _ => {}
    }
}

fn set_box(target: &mut [f32; 4], value: &str, font_size: f32, auto: Option<&mut [bool; 2]>) {
    let parts: Vec<&str> = value.split_whitespace().collect();
    let mut autos = [false; 4];
    let mut values = [0.0f32; 4];
    for (index, part) in parts.iter().enumerate().take(4) {
        autos[index] = *part == "auto";
        values[index] = css::parse_length(part, font_size, None).unwrap_or(0.0);
    }
    // Ordre CSS : 1 valeur = toutes ; 2 = vertical/horizontal ; 3 = haut,
    // horizontal, bas ; 4 = haut, droite, bas, gauche.
    let order: [usize; 4] = match parts.len() {
        1 => [0, 0, 0, 0],
        2 => [0, 1, 0, 1],
        3 => [0, 1, 2, 1],
        4 => [0, 1, 2, 3],
        _ => return,
    };
    for side in 0..4 {
        target[side] = values[order[side]];
    }
    if let Some(auto) = auto {
        auto[0] = autos[order[3]];
        auto[1] = autos[order[1]];
    }
}

fn parse_width(value: &str, font_size: f32) -> Width {
    let value = value.trim();
    if let Some(percent) = value.strip_suffix('%') {
        return percent
            .trim()
            .parse::<f32>()
            .ok()
            .filter(|p| p.is_finite() && *p >= 0.0 && *p <= 100.0)
            .map_or(Width::Auto, Width::Percent);
    }
    match css::parse_length(value, font_size, None) {
        Some(px) if px > 0.0 => Width::Px(px),
        _ => Width::Auto,
    }
}

fn font_size_of(value: &str, parent: f32) -> Option<f32> {
    let size = match value.trim().to_ascii_lowercase().as_str() {
        "xx-small" => 9.0,
        "x-small" => 10.0,
        "small" => 13.0,
        "medium" => 16.0,
        "large" => 18.0,
        "x-large" => 24.0,
        "xx-large" => 32.0,
        "smaller" => parent * 0.83,
        "larger" => parent * 1.2,
        other => css::parse_length(other, parent, Some(parent))?,
    };
    Some(size.clamp(MIN_FONT_SIZE, MAX_FONT_SIZE))
}

fn apply_declaration(style: &mut Style, declaration: &Declaration, parent: &Style) {
    let value = declaration.value.as_str();
    let lower = value.to_ascii_lowercase();
    let font_size = style.font_size;
    match declaration.name.as_str() {
        "display" => {
            style.display = match lower.as_str() {
                "none" => Display::None,
                "inline" | "inline-block" | "inline-flex" | "contents" => Display::Inline,
                "list-item" => Display::ListItem,
                _ => Display::Block, // block, flex, grid, table... : approximé en bloc
            }
        }
        "visibility" if lower == "hidden" || lower == "collapse" => style.display = Display::None,
        "color" => {
            if let Some(color) = css::parse_color(value) {
                style.color = color;
            }
        }
        "background-color" | "background" => {
            // "background: #fff url(...)" : seule la couleur est retenue.
            if let Some(color) = value.split_whitespace().find_map(css::parse_color) {
                style.background = (color[3] > 0).then_some(color);
            }
        }
        "font-weight" => {
            style.bold = match lower.as_str() {
                "bold" | "bolder" => true,
                "normal" | "lighter" => false,
                number => number.parse::<u32>().map_or(style.bold, |w| w >= 600),
            }
        }
        "text-align" => {
            style.align = match lower.as_str() {
                "center" => Align::Center,
                "right" | "end" => Align::Right,
                _ => Align::Left,
            }
        }
        "text-decoration" | "text-decoration-line" => {
            if lower.contains("underline") {
                style.underline = true;
            } else if lower.contains("none") {
                style.underline = false;
            }
        }
        "white-space" => style.pre = lower.starts_with("pre"),
        "line-height" => {
            if let Ok(multiple) = lower.parse::<f32>() {
                style.line_height = multiple.clamp(0.8, 4.0);
            } else if let Some(px) = css::parse_length(value, font_size, Some(font_size)) {
                style.line_height = (px / font_size).clamp(0.8, 4.0);
            } else if lower == "normal" {
                style.line_height = 1.4;
            }
        }
        "list-style" | "list-style-type" => style.list_marker = !lower.contains("none"),
        "margin" => set_box(&mut style.margin, value, font_size, Some(&mut style.margin_auto)),
        "padding" => set_box(&mut style.padding, value, font_size, None),
        "margin-top" | "margin-right" | "margin-bottom" | "margin-left" | "padding-top"
        | "padding-right" | "padding-bottom" | "padding-left" => {
            let (target, side_name) = declaration.name.split_once('-').unwrap_or(("", ""));
            let side = match side_name {
                "top" => 0,
                "right" => 1,
                "bottom" => 2,
                _ => 3,
            };
            let px = css::parse_length(value, font_size, None).unwrap_or(0.0);
            if target == "margin" {
                style.margin[side] = px;
                if side == 1 || side == 3 {
                    style.margin_auto[usize::from(side == 1)] = lower == "auto";
                }
            } else {
                style.padding[side] = px.max(0.0);
            }
        }
        "width" => style.width = parse_width(value, font_size),
        "max-width" => style.max_width = parse_width(value, font_size),
        _ => {}
    }
    let _ = parent;
}

/// Applique une liste de déclarations : la taille de police d'abord (les
/// autres longueurs en « em » en dépendent).
fn apply_all<'a>(style: &mut Style, declarations: impl Iterator<Item = &'a Declaration> + Clone, parent: &Style) {
    for declaration in declarations.clone() {
        if declaration.name == "font-size" {
            if let Some(size) = font_size_of(&declaration.value, parent.font_size) {
                style.font_size = size;
            }
        } else if declaration.name == "font" {
            // Raccourci "font: bold 14px/1.2 sans-serif" : taille et graisse.
            for part in declaration.value.split_whitespace() {
                let size = part.split('/').next().unwrap_or(part);
                if let Some(px) = css::parse_length(size, parent.font_size, Some(parent.font_size)) {
                    style.font_size = px.clamp(MIN_FONT_SIZE, MAX_FONT_SIZE);
                } else if part == "bold" || part.parse::<u32>().is_ok_and(|w| w >= 600) {
                    style.bold = true;
                }
            }
        }
    }
    for declaration in declarations {
        apply_declaration(style, declaration, parent);
    }
}

/// Règles indexées par le sujet de leur sélecteur (pour ne pas tester toutes
/// les règles sur tous les éléments).
struct RuleIndex<'a> {
    by_id: HashMap<&'a str, Vec<(usize, usize)>>,
    by_class: HashMap<&'a str, Vec<(usize, usize)>>,
    by_tag: HashMap<&'a str, Vec<(usize, usize)>>,
    universal: Vec<(usize, usize)>,
}

impl<'a> RuleIndex<'a> {
    fn new(rules: &'a [Rule]) -> Self {
        let mut index = RuleIndex {
            by_id: HashMap::new(),
            by_class: HashMap::new(),
            by_tag: HashMap::new(),
            universal: Vec::new(),
        };
        for (rule_index, rule) in rules.iter().enumerate() {
            for (selector_index, selector) in rule.selectors.iter().enumerate() {
                let key = (rule_index, selector_index);
                let subject = selector.parts.last().expect("sélecteur non vide");
                if let Some(id) = &subject.id {
                    index.by_id.entry(id).or_default().push(key);
                } else if let Some(class) = subject.classes.first() {
                    index.by_class.entry(class).or_default().push(key);
                } else if let Some(tag) = &subject.tag {
                    index.by_tag.entry(tag).or_default().push(key);
                } else {
                    index.universal.push(key);
                }
            }
        }
        index
    }
}

fn compound_matches(document: &Document, node: NodeId, compound: &css::Compound) -> bool {
    let NodeKind::Element { tag, .. } = &document.nodes[node].kind else {
        return false;
    };
    if compound.tag.as_ref().is_some_and(|t| t != tag) {
        return false;
    }
    if let Some(id) = &compound.id {
        if document.attribute(node, "id") != Some(id.as_str()) {
            return false;
        }
    }
    if !compound.classes.is_empty() {
        let classes = document.attribute(node, "class").unwrap_or("");
        if !compound.classes.iter().all(|c| classes.split_whitespace().any(|x| x == c)) {
            return false;
        }
    }
    true
}

fn selector_matches(document: &Document, node: NodeId, selector: &css::Selector) -> bool {
    let (subject, ancestors) = selector.parts.split_last().expect("sélecteur non vide");
    if !compound_matches(document, node, subject) {
        return false;
    }
    let mut current = document.nodes[node].parent;
    for part in ancestors.iter().rev() {
        loop {
            let Some(ancestor) = current else {
                return false;
            };
            current = document.nodes[ancestor].parent;
            if compound_matches(document, ancestor, part) {
                break;
            }
        }
    }
    true
}

/// Style de chaque nœud (None pour les textes et le document).
pub fn compute(document: &Document) -> Vec<Option<Style>> {
    let mut rules = Vec::new();
    for sheet in &document.style_sheets {
        css::parse_stylesheet(sheet, &mut rules);
    }
    let index = RuleIndex::new(&rules);
    let mut styles: Vec<Option<Style>> = vec![None; document.nodes.len()];
    let root = Style::root();

    // Parcours en profondeur sans récursion (pile explicite).
    let mut stack: Vec<NodeId> = document.nodes[ROOT].children.iter().rev().copied().collect();
    while let Some(node) = stack.pop() {
        let NodeKind::Element { tag, .. } = &document.nodes[node].kind else {
            continue;
        };
        let parent_style = document.nodes[node]
            .parent
            .and_then(|p| styles[p].as_ref())
            .unwrap_or(&root)
            .clone();
        let mut style = parent_style.inherit();
        apply_defaults(tag, &mut style, parent_style.font_size);

        // Règles de la page qui s'appliquent, par spécificité puis ordre.
        let mut candidates: Vec<(usize, usize)> = Vec::new();
        if let Some(id) = document.attribute(node, "id") {
            candidates.extend(index.by_id.get(id).into_iter().flatten());
        }
        if let Some(classes) = document.attribute(node, "class") {
            for class in classes.split_whitespace().take(32) {
                candidates.extend(index.by_class.get(class).into_iter().flatten());
            }
        }
        candidates.extend(index.by_tag.get(tag.as_str()).into_iter().flatten());
        candidates.extend(index.universal.iter());
        let mut matched: Vec<((u32, u32, u32), usize)> = candidates
            .into_iter()
            .filter(|&(r, s)| selector_matches(document, node, &rules[r].selectors[s]))
            .map(|(r, s)| (rules[r].selectors[s].specificity, r))
            .collect();
        matched.sort();
        matched.dedup_by_key(|(_, r)| *r);
        for (_, rule_index) in &matched {
            apply_all(&mut style, rules[*rule_index].declarations.iter(), &parent_style);
        }
        if let Some(inline) = document.attribute(node, "style") {
            let declarations = css::parse_declarations(inline);
            apply_all(&mut style, declarations.iter(), &parent_style);
        }
        if document.attribute(node, "hidden").is_some() {
            style.display = Display::None;
        }
        if tag == "input" && document.attribute(node, "type").is_some_and(|t| t.eq_ignore_ascii_case("hidden")) {
            style.display = Display::None;
        }

        let hidden = style.display == Display::None;
        styles[node] = Some(style);
        if !hidden {
            stack.extend(document.nodes[node].children.iter().rev().copied());
        }
    }
    styles
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::html;

    fn style_of(html_text: &str, tag: &str) -> Style {
        let document = html::parse(html_text);
        let styles = compute(&document);
        let id = (0..document.nodes.len()).find(|&id| document.tag(id) == Some(tag)).unwrap();
        styles[id].clone().unwrap()
    }

    #[test]
    fn defaults() {
        let h1 = style_of("<h1>t</h1>", "h1");
        assert_eq!(h1.font_size, 32.0);
        assert!(h1.bold);
        assert_eq!(style_of("<a href=x>l</a>", "a").underline, true);
        assert_eq!(style_of("<script>x</script><p>a</p>", "p").display, Display::Block);
    }

    #[test]
    fn rules_and_specificity() {
        let html_text = "<style>p { color: red } .x { color: blue } #y { color: green } p { font-size: 20px }</style>\
                         <p class=x id=y>t</p>";
        let p = style_of(html_text, "p");
        assert_eq!(p.color, [0, 128, 0, 255]);
        assert_eq!(p.font_size, 20.0);
    }

    #[test]
    fn descendant_and_inline_style() {
        let html_text = "<style>nav a { color: red } a:hover { color: blue }</style>\
                         <nav><ul><li><a href=x style='font-weight:bold'>l</a></li></ul></nav>";
        let a = style_of(html_text, "a");
        assert_eq!(a.color, [255, 0, 0, 255]);
        assert!(a.bold);
    }

    #[test]
    fn inheritance_and_em() {
        let html_text = "<div style='font-size:20px;color:#00f;margin:2em'><span style='font-size:1.5em'>x</span></div>";
        let span = style_of(html_text, "span");
        assert_eq!(span.font_size, 30.0);
        assert_eq!(span.color, [0, 0, 255, 255]);
        assert_eq!(span.margin, [0.0; 4]);
        assert_eq!(style_of(html_text, "div").margin, [40.0; 4]);
    }

    #[test]
    fn hidden_things() {
        assert_eq!(style_of("<p hidden>x</p>", "p").display, Display::None);
        assert_eq!(style_of("<p style='display:none'>x</p>", "p").display, Display::None);
        assert_eq!(style_of("<input type=hidden>", "input").display, Display::None);
        assert_eq!(style_of("<iframe src=x></iframe>", "iframe").display, Display::None);
        assert_eq!(style_of("<noscript>x</noscript>", "noscript").display, Display::Block);
    }

    #[test]
    fn font_size_is_clamped() {
        assert_eq!(style_of("<p style='font-size:100000px'>x</p>", "p").font_size, MAX_FONT_SIZE);
        assert_eq!(style_of("<p style='font-size:0.0001px'>x</p>", "p").font_size, MIN_FONT_SIZE);
    }

    #[test]
    fn margin_auto() {
        let div = style_of("<div style='margin:0 auto;max-width:600px'>x</div>", "div");
        assert_eq!(div.margin_auto, [true, true]);
        assert_eq!(div.max_width, Width::Px(600.0));
    }
}
