//! Mise en page : blocs les uns sous les autres, texte en lignes avec retour
//! à la ligne automatique. Produit une liste de choses à dessiner (rectangles
//! et textes) en pixels CSS, et la position des liens.

use crate::css::Color;
use crate::fonts::Fonts;
use crate::html::{Document, NodeId, NodeKind, ROOT};
use crate::style::{Align, Display, Style, Width};

/// Hauteur maximale mise en page (pixels CSS). Au-delà, la page est coupée.
pub const MAX_HEIGHT: f32 = 1_000_000.0;
/// Taille maximale d'un lien transmis au core.
pub const MAX_HREF_BYTES: usize = 8 * 1024;
/// Marges extrêmes ramenées à ces bornes.
const MAX_MARGIN: f32 = 2_000.0;

const GRAY: Color = [110, 110, 110, 255];
const LIGHT_GRAY: Color = [200, 200, 200, 255];

#[derive(Debug, Clone, PartialEq)]
pub enum Item {
    Rect { x: f32, y: f32, w: f32, h: f32, color: Color },
    Text { x: f32, baseline: f32, size: f32, bold: bool, color: Color, text: String },
}

#[derive(Debug, Clone)]
pub struct Link {
    pub x: f32,
    pub y: f32,
    pub w: f32,
    pub h: f32,
    /// Index dans `Layout::hrefs`. SECURITY: pas de copie de l'adresse par
    /// morceau de texte (un long lien sur des milliers de lignes ferait
    /// exploser la mémoire).
    pub href: usize,
}

#[derive(Debug)]
pub struct Layout {
    pub width: f32,
    pub height: f32,
    pub background: Color,
    pub items: Vec<Item>,
    pub links: Vec<Link>,
    pub hrefs: Vec<String>,
}

impl Layout {
    /// Lien à cette position (pixels CSS, coordonnées du document).
    pub fn link_at(&self, x: f32, y: f32) -> Option<&str> {
        self.links
            .iter()
            .rev()
            .find(|l| x >= l.x && x < l.x + l.w && y >= l.y && y < l.y + l.h)
            .and_then(|l| self.hrefs.get(l.href))
            .map(String::as_str)
    }
}

#[derive(Debug, Clone, Copy, PartialEq)]
struct TextStyle {
    size: f32,
    bold: bool,
    color: Color,
    underline: bool,
    line_height: f32,
}

impl TextStyle {
    fn of(style: &Style) -> TextStyle {
        TextStyle {
            size: style.font_size,
            bold: style.bold,
            color: style.color,
            underline: style.underline,
            line_height: style.line_height,
        }
    }
}

enum Token {
    Word { text: String, style: TextStyle, link: Option<usize> },
    Space(TextStyle),
    /// Espace fixe (entre cellules de tableau).
    Gap(f32),
    Break(TextStyle),
    /// Champ de formulaire : cadre avec un texte gris.
    Field { w: f32, h: f32, label: String, style: TextStyle },
}

struct Placed {
    x: f32,
    w: f32,
    kind: PlacedKind,
}

enum PlacedKind {
    Text { text: String, style: TextStyle, link: Option<usize> },
    Field { h: f32, label: String, style: TextStyle },
}

fn is_html_space(c: char) -> bool {
    matches!(c, ' ' | '\t' | '\n' | '\r' | '\x0c')
}

/// SECURITY: lien http/https ou relatif uniquement (pas de javascript:,
/// data:, file:...). Le core revérifie de toute façon chaque lien demandé.
fn is_web_or_relative(href: &str) -> bool {
    // Comme les navigateurs : tabulations et retours à la ligne ignorés
    // ("java\tscript:" = "javascript:").
    let cleaned: String = href.chars().filter(|c| !matches!(c, '\t' | '\n' | '\r')).collect();
    let cleaned = cleaned.trim_start_matches(|c: char| c <= ' ');
    let scheme_end = cleaned.find(|c: char| !(c.is_ascii_alphanumeric() || matches!(c, '+' | '-' | '.')));
    match scheme_end {
        Some(end) if end > 0 && cleaned[end..].starts_with(':') && cleaned.as_bytes()[0].is_ascii_alphabetic() => {
            let scheme = cleaned[..end].to_ascii_lowercase();
            scheme == "http" || scheme == "https"
        }
        _ => true, // pas de schéma : lien relatif ("/page", "//site/page", "page")
    }
}

fn width_value(width: Width, available: f32) -> Option<f32> {
    match width {
        Width::Auto => None,
        Width::Px(px) => Some(px),
        Width::Percent(percent) => Some(available * percent / 100.0),
    }
}

struct Layouter<'a> {
    document: &'a Document,
    styles: &'a [Option<Style>],
    fonts: &'a mut Fonts,
    items: Vec<Item>,
    links: Vec<Link>,
    hrefs: Vec<String>,
}

impl<'a> Layouter<'a> {
    fn style(&self, node: NodeId) -> Option<&'a Style> {
        let styles = self.styles;
        styles.get(node).and_then(Option::as_ref)
    }

    /// Met en page les enfants de `node` ; retourne la hauteur utilisée.
    fn layout_children(&mut self, node: NodeId, x: f32, y: f32, width: f32, context: &Style) -> f32 {
        let document = self.document;
        let mut cursor = y;
        let mut previous_margin = 0.0f32;
        let mut tokens = Vec::new();
        let mut list_index = 0usize;
        let ordered = document.tag(node) == Some("ol");

        for &child in &document.nodes[node].children {
            if cursor > MAX_HEIGHT {
                break;
            }
            let Some(style) = self.style(child) else {
                // Texte : contenu en ligne.
                if matches!(document.nodes[child].kind, NodeKind::Text(_)) {
                    self.collect_inline(child, context, None, &mut tokens);
                }
                continue;
            };
            match style.display {
                Display::None => {}
                Display::Inline => self.collect_inline(child, context, None, &mut tokens),
                Display::Block | Display::ListItem => {
                    if !tokens.is_empty() {
                        cursor += self.layout_lines(std::mem::take(&mut tokens), x, cursor, width, context);
                        previous_margin = 0.0;
                    }
                    let marker = if style.display == Display::ListItem {
                        list_index += 1;
                        style
                            .list_marker
                            .then(|| if ordered { format!("{list_index}.") } else { "•".to_owned() })
                    } else {
                        None
                    };
                    let margin_top = style.margin[0].clamp(-MAX_MARGIN, MAX_MARGIN);
                    let margin_bottom = style.margin[2].clamp(-MAX_MARGIN, MAX_MARGIN);
                    // Fusion simple des marges verticales entre deux blocs.
                    let top = cursor - previous_margin + margin_top.max(previous_margin);
                    let bottom = self.layout_block(child, style, x, top, width, marker);
                    cursor = bottom + margin_bottom.max(0.0);
                    previous_margin = margin_bottom.max(0.0);
                }
            }
        }
        if !tokens.is_empty() {
            cursor += self.layout_lines(tokens, x, cursor, width, context);
        }
        cursor - y
    }

    /// Met en page un bloc dont le bord haut (sans marge) est à `top`.
    /// Retourne la position de son bord bas.
    fn layout_block(&mut self, node: NodeId, style: &Style, x: f32, top: f32, available: f32, marker: Option<String>) -> f32 {
        let [_, margin_right, _, margin_left] = style.margin.map(|m| m.clamp(-MAX_MARGIN, MAX_MARGIN));
        let [padding_top, padding_right, padding_bottom, padding_left] = style.padding.map(|p| p.clamp(0.0, MAX_MARGIN));
        let room = (available - margin_left - margin_right).max(0.0);
        let mut box_width = room;
        if let Some(width) = width_value(style.width, available) {
            box_width = box_width.min(width + padding_left + padding_right);
        }
        if let Some(max_width) = width_value(style.max_width, available) {
            box_width = box_width.min(max_width + padding_left + padding_right);
        }
        let mut left = x + margin_left;
        if box_width < room {
            match style.margin_auto {
                [true, true] => left = x + (available - box_width) / 2.0,
                [true, false] => left = x + available - margin_right - box_width,
                _ => {}
            }
        }

        let background_index = style.background.map(|color| {
            self.items.push(Item::Rect { x: left, y: top, w: box_width, h: 0.0, color });
            self.items.len() - 1
        });

        let content_x = left + padding_left;
        let content_y = top + padding_top;
        let content_width = (box_width - padding_left - padding_right).max(1.0);

        if let Some(marker) = marker {
            let size = style.font_size;
            let marker_width = self.fonts.measure(&marker, size, style.bold);
            let line_height = size * style.line_height;
            let ascent = self.fonts.ascent(size, style.bold);
            let baseline = content_y + (line_height - (ascent + 0.3 * size)) / 2.0 + ascent;
            self.items.push(Item::Text {
                x: content_x - marker_width - size * 0.5,
                baseline,
                size,
                bold: style.bold,
                color: style.color,
                text: marker,
            });
        }

        let inner_height = if self.document.tag(node) == Some("hr") {
            self.items.push(Item::Rect { x: left, y: content_y, w: box_width, h: 1.0, color: LIGHT_GRAY });
            1.0
        } else {
            self.layout_children(node, content_x, content_y, content_width, style)
        };
        let bottom = content_y + inner_height + padding_bottom;
        if let Some(index) = background_index {
            if let Item::Rect { h, .. } = &mut self.items[index] {
                *h = bottom - top;
            }
        }
        bottom
    }

    fn add_link(&mut self, href: &str) -> Option<usize> {
        let href = href.trim();
        if href.is_empty() || href.starts_with('#') || href.len() > MAX_HREF_BYTES || !is_web_or_relative(href) {
            return None;
        }
        self.hrefs.push(href.to_owned());
        Some(self.hrefs.len() - 1)
    }

    fn push_text(&mut self, text: &str, style: TextStyle, pre: bool, link: Option<usize>, tokens: &mut Vec<Token>) {
        if pre {
            for (index, line) in text.split('\n').enumerate() {
                if index > 0 {
                    tokens.push(Token::Break(style));
                }
                let line = line.replace('\t', "    ").replace('\r', "");
                if !line.is_empty() {
                    tokens.push(Token::Word { text: line, style, link });
                }
            }
            return;
        }
        let mut word = String::new();
        for c in text.chars() {
            if is_html_space(c) {
                if !word.is_empty() {
                    tokens.push(Token::Word { text: std::mem::take(&mut word), style, link });
                }
                if !matches!(tokens.last(), Some(Token::Space(_)) | Some(Token::Break(_)) | None) {
                    tokens.push(Token::Space(style));
                }
            } else {
                word.push(c);
            }
        }
        if !word.is_empty() {
            tokens.push(Token::Word { text: word, style, link });
        }
    }

    /// Rassemble le contenu en ligne de `node` (texte, liens, gras...).
    fn collect_inline(&mut self, node: NodeId, parent: &Style, link: Option<usize>, tokens: &mut Vec<Token>) {
        let document = self.document;
        match &document.nodes[node].kind {
            NodeKind::Text(text) => {
                self.push_text(text, TextStyle::of(parent), parent.pre, link, tokens);
            }
            NodeKind::Element { tag, .. } => {
                let Some(style) = self.style(node) else {
                    return;
                };
                if style.display == Display::None {
                    return;
                }
                let text_style = TextStyle::of(style);
                let block = matches!(style.display, Display::Block | Display::ListItem);
                if block {
                    tokens.push(Token::Break(text_style));
                }
                let mut link = link;
                match tag.as_str() {
                    "br" => tokens.push(Token::Break(text_style)),
                    "a" => {
                        if let Some(href) = document.attribute(node, "href") {
                            link = self.add_link(href);
                        }
                    }
                    "img" => {
                        let alt = document.attribute(node, "alt").unwrap_or("").trim();
                        let label = if alt.is_empty() { "[image]".to_owned() } else { format!("[image : {alt}]") };
                        let gray = TextStyle { color: GRAY, ..text_style };
                        self.push_text(&label, gray, false, link, tokens);
                        tokens.push(Token::Space(gray));
                    }
                    "input" => {
                        let kind = document.attribute(node, "type").unwrap_or("text").to_ascii_lowercase();
                        let value = document.attribute(node, "value").unwrap_or("");
                        let gray = TextStyle { color: GRAY, ..text_style };
                        match kind.as_str() {
                            "submit" | "button" | "reset" => {
                                let label = if value.is_empty() { "Envoyer" } else { value };
                                self.push_text(&format!("[ {label} ]"), gray, false, link, tokens);
                            }
                            "checkbox" => self.push_text("[ ]", gray, false, link, tokens),
                            "radio" => self.push_text("( )", gray, false, link, tokens),
                            "image" => self.push_text("[image]", gray, false, link, tokens),
                            _ => {
                                let placeholder = document.attribute(node, "placeholder").unwrap_or("");
                                // SECURITY: un mot de passe n'est jamais dessiné.
                                let label = if value.is_empty() || kind == "password" { placeholder } else { value };
                                tokens.push(Token::Field {
                                    w: 180.0,
                                    h: text_style.size * 1.5,
                                    label: label.to_owned(),
                                    style: gray,
                                });
                            }
                        }
                    }
                    "textarea" => {
                        tokens.push(Token::Field { w: 280.0, h: text_style.size * 4.0, label: String::new(), style: TextStyle { color: GRAY, ..text_style } });
                    }
                    _ => {}
                }
                if !matches!(tag.as_str(), "br" | "img" | "input" | "textarea") {
                    for &child in &document.nodes[node].children {
                        self.collect_inline(child, style, link, tokens);
                    }
                }
                if matches!(tag.as_str(), "td" | "th") {
                    tokens.push(Token::Gap(16.0));
                }
                if block {
                    tokens.push(Token::Break(text_style));
                }
            }
            NodeKind::Document => {}
        }
    }

    /// Place le contenu en ligne en lignes de largeur `width`. Retourne la
    /// hauteur totale.
    fn layout_lines(&mut self, tokens: Vec<Token>, x: f32, y: f32, width: f32, context: &Style) -> f32 {
        let mut lines: Vec<(Vec<Placed>, f32, TextStyle)> = Vec::new();
        let mut line: Vec<Placed> = Vec::new();
        let mut cursor = 0.0f32;
        let mut pending_space = 0.0f32;
        let mut last_style = TextStyle::of(context);

        let finish = |line: &mut Vec<Placed>, cursor: &mut f32, style: TextStyle, lines: &mut Vec<(Vec<Placed>, f32, TextStyle)>| {
            lines.push((std::mem::take(line), *cursor, style));
            *cursor = 0.0;
        };

        for token in tokens {
            match token {
                Token::Word { text, style, link } => {
                    let w = self.fonts.measure(&text, style.size, style.bold);
                    if !line.is_empty() && cursor + pending_space + w > width {
                        finish(&mut line, &mut cursor, style, &mut lines);
                        pending_space = 0.0;
                    }
                    if !line.is_empty() {
                        // Même style et même lien : on prolonge le texte précédent
                        // (soulignement continu, moins d'éléments à dessiner).
                        let space = self.fonts.advance(' ', style.size, style.bold);
                        if let Some(Placed { w: last_w, kind: PlacedKind::Text { text: last_text, style: last, link: last_link }, .. }) = line.last_mut() {
                            if *last == style && *last_link == link && (pending_space - space).abs() < 0.01 {
                                last_text.push(' ');
                                last_text.push_str(&text);
                                *last_w += pending_space + w;
                                cursor += pending_space + w;
                                pending_space = 0.0;
                                last_style = style;
                                continue;
                            }
                        }
                        cursor += pending_space;
                    }
                    pending_space = 0.0;
                    line.push(Placed { x: cursor, w, kind: PlacedKind::Text { text, style, link } });
                    cursor += w;
                    last_style = style;
                }
                Token::Field { w, h, label, style } => {
                    if !line.is_empty() && cursor + pending_space + w > width {
                        finish(&mut line, &mut cursor, style, &mut lines);
                        pending_space = 0.0;
                    }
                    if !line.is_empty() {
                        cursor += pending_space;
                    }
                    pending_space = 0.0;
                    line.push(Placed { x: cursor, w, kind: PlacedKind::Field { h, label, style } });
                    cursor += w;
                    last_style = style;
                }
                Token::Space(style) => {
                    if !line.is_empty() {
                        pending_space = self.fonts.advance(' ', style.size, style.bold);
                    }
                }
                Token::Gap(gap) => {
                    if !line.is_empty() {
                        pending_space = pending_space.max(gap);
                    }
                }
                Token::Break(style) => {
                    let style = if line.is_empty() { style } else { last_style };
                    finish(&mut line, &mut cursor, style, &mut lines);
                    pending_space = 0.0;
                }
            }
        }
        if !line.is_empty() {
            finish(&mut line, &mut cursor, last_style, &mut lines);
        }

        // Supprime les lignes vides en début et fin (sauts de ligne parasites
        // autour des blocs), garde celles du milieu (<br><br>).
        let first = lines.iter().position(|(l, _, _)| !l.is_empty()).unwrap_or(lines.len());
        lines.drain(..first);
        while lines.last().is_some_and(|(l, _, _)| l.is_empty()) {
            lines.pop();
        }

        let mut top = y;
        for (placed, line_width, empty_style) in lines {
            let mut max_size = 0.0f32;
            let mut line_height = 0.0f32;
            for item in &placed {
                match &item.kind {
                    PlacedKind::Text { style, .. } => {
                        max_size = max_size.max(style.size);
                        line_height = line_height.max(style.size * style.line_height);
                    }
                    PlacedKind::Field { h, style, .. } => {
                        max_size = max_size.max(style.size);
                        line_height = line_height.max(h + 4.0);
                    }
                }
            }
            if placed.is_empty() {
                max_size = empty_style.size;
                line_height = empty_style.size * empty_style.line_height;
            }
            let ascent = self.fonts.ascent(max_size, false);
            let baseline = top + (line_height - (ascent + 0.3 * max_size)) / 2.0 + ascent;
            let offset = match context.align {
                Align::Left => 0.0,
                Align::Center => ((width - line_width) / 2.0).max(0.0),
                Align::Right => (width - line_width).max(0.0),
            };
            for item in placed {
                let item_x = x + offset + item.x;
                match item.kind {
                    PlacedKind::Text { text, style, link } => {
                        if style.underline {
                            self.items.push(Item::Rect {
                                x: item_x,
                                y: baseline + style.size * 0.12,
                                w: item.w,
                                h: (style.size / 14.0).max(1.0),
                                color: style.color,
                            });
                        }
                        if let Some(index) = link {
                            self.links.push(Link { x: item_x, y: top, w: item.w, h: line_height, href: index });
                        }
                        self.items.push(Item::Text { x: item_x, baseline, size: style.size, bold: style.bold, color: style.color, text });
                    }
                    PlacedKind::Field { h, label, style } => {
                        let field_top = baseline - h + 0.3 * style.size;
                        for (rx, ry, rw, rh) in [
                            (item_x, field_top, item.w, 1.0),
                            (item_x, field_top + h - 1.0, item.w, 1.0),
                            (item_x, field_top, 1.0, h),
                            (item_x + item.w - 1.0, field_top, 1.0, h),
                        ] {
                            self.items.push(Item::Rect { x: rx, y: ry, w: rw, h: rh, color: LIGHT_GRAY });
                        }
                        // Texte du champ, coupé pour tenir dans le cadre.
                        let mut shown = String::new();
                        let mut shown_width = 0.0;
                        for c in label.chars() {
                            let advance = self.fonts.advance(c, style.size, false);
                            if shown_width + advance > item.w - 10.0 {
                                break;
                            }
                            shown_width += advance;
                            shown.push(c);
                        }
                        if !shown.is_empty() {
                            let text_baseline = field_top + h / 2.0 + style.size * 0.35;
                            self.items.push(Item::Text { x: item_x + 5.0, baseline: text_baseline, size: style.size, bold: false, color: GRAY, text: shown });
                        }
                    }
                }
            }
            top += line_height;
        }
        top - y
    }
}

/// Couleur de fond de la page : celle de <body>, sinon de <html>, sinon blanc.
fn page_background(document: &Document, styles: &[Option<Style>]) -> Color {
    for tag in ["body", "html"] {
        let found = (0..document.nodes.len())
            .find(|&id| document.tag(id) == Some(tag))
            .and_then(|id| styles[id].as_ref())
            .and_then(|style| style.background);
        if let Some(color) = found {
            return [color[0], color[1], color[2], 255];
        }
    }
    [255, 255, 255, 255]
}

pub fn layout(document: &Document, styles: &[Option<Style>], fonts: &mut Fonts, width: f32) -> Layout {
    let mut layouter = Layouter { document, styles, fonts, items: Vec::new(), links: Vec::new(), hrefs: Vec::new() };
    let root_style = crate::style::root_style();
    let height = layouter.layout_children(ROOT, 0.0, 0.0, width, &root_style);
    Layout {
        width,
        height: height.clamp(0.0, MAX_HEIGHT),
        background: page_background(document, styles),
        items: layouter.items,
        links: layouter.links,
        hrefs: layouter.hrefs,
    }
}

#[cfg(test)]
mod tests {
    use super::is_web_or_relative;

    #[test]
    fn only_web_or_relative_links() {
        for ok in ["https://a.ch/", "HTTP://a.ch", "/page", "//a.ch/x", "page.html", "?q=1", "a/b:c"] {
            assert!(is_web_or_relative(ok), "{ok}");
        }
        for refused in ["javascript:alert(1)", "JaVaScRiPt:x", "java\tscript:x", "java\nscript:x",
                        "data:text/html,x", "file:///C:/", "vbscript:x", "mailto:a@b.ch", "\u{1}javascript:x"] {
            assert!(!is_web_or_relative(refused), "{refused:?}");
        }
    }
}
