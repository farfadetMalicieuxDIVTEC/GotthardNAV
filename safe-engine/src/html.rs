//! Analyseur HTML jouet : transforme le texte d'une page en arbre de nœuds.
//!
//! Volontairement simple (pas la spécification HTML5 complète), mais robuste :
//! le HTML vient du web, il est considéré comme hostile.
//!
//! SECURITY:
//! - le contenu des balises <script> est jeté sans être lu ;
//! - profondeur de l'arbre, nombre de nœuds et d'attributs limités (une page
//!   piégée ne peut pas épuiser la mémoire ou la pile) ;
//! - aucune ressource externe n'est chargée (images, CSS, polices...).

pub type NodeId = usize;

/// Profondeur maximale de l'arbre (au-delà, les éléments sont aplatis).
pub const MAX_DEPTH: usize = 256;
/// Nombre maximal de nœuds (au-delà, le reste de la page est ignoré).
pub const MAX_NODES: usize = 200_000;
/// Nombre maximal d'attributs par élément.
pub const MAX_ATTRIBUTES: usize = 64;
/// Taille maximale d'une valeur d'attribut (au-delà, elle est tronquée).
pub const MAX_ATTRIBUTE_LENGTH: usize = 8 * 1024;
/// Taille maximale du titre de la page, en caractères.
pub const MAX_TITLE_CHARS: usize = 512;

#[derive(Debug)]
pub enum NodeKind {
    Document,
    Element { tag: String, attributes: Vec<(String, String)> },
    Text(String),
}

#[derive(Debug)]
pub struct Node {
    pub kind: NodeKind,
    pub parent: Option<NodeId>,
    pub children: Vec<NodeId>,
}

#[derive(Debug)]
pub struct Document {
    pub nodes: Vec<Node>,
    /// Contenu des balises <style>, dans l'ordre.
    pub style_sheets: Vec<String>,
    pub title: String,
}

pub const ROOT: NodeId = 0;

impl Document {
    pub fn tag(&self, id: NodeId) -> Option<&str> {
        match &self.nodes[id].kind {
            NodeKind::Element { tag, .. } => Some(tag),
            _ => None,
        }
    }

    pub fn attribute(&self, id: NodeId, name: &str) -> Option<&str> {
        match &self.nodes[id].kind {
            NodeKind::Element { attributes, .. } => attributes
                .iter()
                .find(|(n, _)| n == name)
                .map(|(_, v)| v.as_str()),
            _ => None,
        }
    }
}

/// Éléments sans contenu ni balise de fin.
fn is_void(tag: &str) -> bool {
    matches!(
        tag,
        "area" | "base" | "br" | "col" | "embed" | "hr" | "img" | "input" | "link" | "meta"
            | "param" | "source" | "track" | "wbr"
    )
}

/// Éléments dont le contenu est du texte brut jusqu'à leur balise de fin.
fn is_raw_text(tag: &str) -> bool {
    matches!(tag, "script" | "style" | "title" | "textarea" | "xmp" | "noembed")
}

/// Éléments de type bloc qui ferment un <p> ouvert.
fn closes_paragraph(tag: &str) -> bool {
    matches!(
        tag,
        "address" | "article" | "aside" | "blockquote" | "details" | "div" | "dl" | "fieldset"
            | "figcaption" | "figure" | "footer" | "form" | "h1" | "h2" | "h3" | "h4" | "h5"
            | "h6" | "header" | "hr" | "main" | "menu" | "nav" | "ol" | "p" | "pre"
            | "section" | "table" | "ul"
    )
}

/// Convertit les octets reçus en texte : UTF-8 si possible, sinon Latin-1
/// (Windows-1252 simplifié). Jamais d'erreur.
pub fn decode(bytes: &[u8]) -> String {
    let bytes = bytes.strip_prefix(b"\xEF\xBB\xBF").unwrap_or(bytes);
    match std::str::from_utf8(bytes) {
        Ok(text) => text.to_owned(),
        Err(_) => bytes.iter().map(|&b| b as char).collect(),
    }
}

fn named_entity(name: &str) -> Option<char> {
    Some(match name {
        "amp" => '&',
        "lt" => '<',
        "gt" => '>',
        "quot" => '"',
        "apos" => '\'',
        "nbsp" => '\u{a0}',
        "copy" => '©',
        "reg" => '®',
        "trade" => '™',
        "mdash" => '—',
        "ndash" => '–',
        "hellip" => '…',
        "laquo" => '«',
        "raquo" => '»',
        "lsquo" => '‘',
        "rsquo" => '’',
        "ldquo" => '“',
        "rdquo" => '”',
        "bull" => '•',
        "middot" => '·',
        "times" => '×',
        "euro" => '€',
        "deg" => '°',
        "eacute" => 'é',
        "egrave" => 'è',
        "ecirc" => 'ê',
        "euml" => 'ë',
        "agrave" => 'à',
        "acirc" => 'â',
        "auml" => 'ä',
        "ccedil" => 'ç',
        "icirc" => 'î',
        "iuml" => 'ï',
        "ocirc" => 'ô',
        "ouml" => 'ö',
        "ugrave" => 'ù',
        "ucirc" => 'û',
        "uuml" => 'ü',
        "Eacute" => 'É',
        "Agrave" => 'À',
        "Ccedil" => 'Ç',
        "Auml" => 'Ä',
        "Ouml" => 'Ö',
        "Uuml" => 'Ü',
        "szlig" => 'ß',
        _ => return None,
    })
}

/// Remplace les entités (&amp;, &#233;, &#xE9;...) par leurs caractères.
pub fn decode_entities(text: &str) -> String {
    if !text.contains('&') {
        return text.to_owned();
    }
    let mut out = String::with_capacity(text.len());
    let mut rest = text;
    while let Some(position) = rest.find('&') {
        out.push_str(&rest[..position]);
        rest = &rest[position..];
        // Cherche le ';' dans les 32 octets suivants.
        let end = rest.as_bytes().iter().take(32).position(|&b| b == b';');
        let decoded = end.and_then(|end| {
            let body = &rest[1..end];
            let c = if let Some(number) = body.strip_prefix('#') {
                let value = if let Some(hex) = number.strip_prefix(['x', 'X']) {
                    u32::from_str_radix(hex, 16).ok()
                } else {
                    number.parse::<u32>().ok()
                };
                // Code invalide, nul ou demi-paire UTF-16 : caractère de remplacement.
                Some(value.and_then(char::from_u32).filter(|c| *c != '\0').unwrap_or('\u{FFFD}'))
            } else {
                named_entity(body)
            };
            c.map(|c| (c, end + 1))
        });
        match decoded {
            Some((c, length)) => {
                out.push(c);
                rest = &rest[length..];
            }
            None => {
                out.push('&');
                rest = &rest[1..];
            }
        }
    }
    out.push_str(rest);
    out
}

struct Builder {
    document: Document,
    stack: Vec<NodeId>,
}

impl Builder {
    fn new() -> Self {
        Builder {
            document: Document {
                nodes: vec![Node { kind: NodeKind::Document, parent: None, children: Vec::new() }],
                style_sheets: Vec::new(),
                title: String::new(),
            },
            stack: vec![ROOT],
        }
    }

    fn full(&self) -> bool {
        self.document.nodes.len() >= MAX_NODES
    }

    fn current(&self) -> NodeId {
        *self.stack.last().unwrap_or(&ROOT)
    }

    fn current_tag(&self) -> Option<&str> {
        self.document.tag(self.current())
    }

    fn add_node(&mut self, kind: NodeKind) -> Option<NodeId> {
        if self.full() {
            return None;
        }
        let parent = self.current();
        let id = self.document.nodes.len();
        self.document.nodes.push(Node { kind, parent: Some(parent), children: Vec::new() });
        self.document.nodes[parent].children.push(id);
        Some(id)
    }

    /// Ferme les éléments ouverts jusqu'à `tag` (inclus), sans dépasser les
    /// éléments `boundaries`. Retourne true si `tag` était ouvert.
    fn close_up_to(&mut self, tag: &str, boundaries: &[&str]) -> bool {
        for index in (1..self.stack.len()).rev() {
            let open = self.document.tag(self.stack[index]).unwrap_or("");
            if open == tag {
                self.stack.truncate(index);
                return true;
            }
            if boundaries.contains(&open) {
                return false;
            }
        }
        false
    }

    fn start(&mut self, tag: String, attributes: Vec<(String, String)>) {
        // Fermetures implicites les plus courantes.
        if closes_paragraph(&tag) && self.current_tag() == Some("p") {
            self.stack.pop();
        }
        match tag.as_str() {
            "li" => {
                self.close_up_to("li", &["ul", "ol", "menu"]);
            }
            "dt" | "dd" => {
                if !self.close_up_to("dt", &["dl"]) {
                    self.close_up_to("dd", &["dl"]);
                }
            }
            "tr" => {
                self.close_up_to("tr", &["table"]);
            }
            "td" | "th" => {
                if !self.close_up_to("td", &["tr", "table"]) {
                    self.close_up_to("th", &["tr", "table"]);
                }
            }
            "option" => {
                self.close_up_to("option", &["select"]);
            }
            _ => {}
        }

        let void = is_void(&tag);
        let Some(id) = self.add_node(NodeKind::Element { tag, attributes }) else {
            return;
        };
        // SECURITY: au-delà de MAX_DEPTH, l'élément est ajouté mais pas
        // « ouvert » : son contenu va dans son parent (arbre aplati).
        if !void && self.stack.len() < MAX_DEPTH {
            self.stack.push(id);
        }
    }

    /// Balise de fin : ferme l'élément ouvert du même nom (et ceux qu'il
    /// contient). Une balise de fin sans élément ouvert est ignorée.
    fn end(&mut self, tag: &str) {
        self.close_up_to(tag, &[]);
    }

    fn text(&mut self, text: &str) {
        if text.is_empty() {
            return;
        }
        let parent = self.current();
        // Fusionne avec le nœud texte précédent s'il y en a un.
        if let Some(&last) = self.document.nodes[parent].children.last() {
            if let NodeKind::Text(existing) = &mut self.document.nodes[last].kind {
                existing.push_str(text);
                return;
            }
        }
        self.add_node(NodeKind::Text(text.to_owned()));
    }
}

fn starts_with_ignore_case(haystack: &[u8], needle: &[u8]) -> bool {
    haystack.len() >= needle.len() && haystack[..needle.len()].eq_ignore_ascii_case(needle)
}

/// Position de `needle` (insensible à la casse) dans `haystack`.
fn find_ignore_case(haystack: &[u8], needle: &[u8]) -> Option<usize> {
    if needle.is_empty() || haystack.len() < needle.len() {
        return None;
    }
    (0..=haystack.len() - needle.len()).find(|&i| starts_with_ignore_case(&haystack[i..], needle))
}

fn find(haystack: &[u8], needle: &[u8]) -> Option<usize> {
    if needle.is_empty() || haystack.len() < needle.len() {
        return None;
    }
    haystack.windows(needle.len()).position(|window| window == needle)
}

fn is_name_byte(b: u8) -> bool {
    b.is_ascii_alphanumeric() || b == b'-' || b == b'_' || b == b':'
}

fn truncate_chars(text: &str, max_bytes: usize) -> &str {
    if text.len() <= max_bytes {
        return text;
    }
    let mut end = max_bytes;
    while !text.is_char_boundary(end) {
        end -= 1;
    }
    &text[..end]
}

/// Lit une balise ouvrante à partir de `start` (qui pointe sur '<').
/// Retourne (nom, attributs, position après '>').
fn parse_start_tag(text: &str, start: usize) -> (String, Vec<(String, String)>, usize) {
    let bytes = text.as_bytes();
    let mut i = start + 1;
    let name_start = i;
    while i < bytes.len() && is_name_byte(bytes[i]) {
        i += 1;
    }
    let tag = text[name_start..i].to_ascii_lowercase();
    let mut attributes: Vec<(String, String)> = Vec::new();

    loop {
        while i < bytes.len() && (bytes[i].is_ascii_whitespace() || bytes[i] == b'/') {
            i += 1;
        }
        if i >= bytes.len() {
            return (tag, attributes, i);
        }
        if bytes[i] == b'>' {
            return (tag, attributes, i + 1);
        }
        // Nom d'attribut.
        let attribute_start = i;
        while i < bytes.len()
            && !bytes[i].is_ascii_whitespace()
            && !matches!(bytes[i], b'=' | b'>' | b'/')
        {
            i += 1;
        }
        if i == attribute_start {
            i += 1; // caractère inattendu : on avance pour ne jamais boucler
            continue;
        }
        let name = text[attribute_start..i].to_ascii_lowercase();
        while i < bytes.len() && bytes[i].is_ascii_whitespace() {
            i += 1;
        }
        let mut value = String::new();
        if i < bytes.len() && bytes[i] == b'=' {
            i += 1;
            while i < bytes.len() && bytes[i].is_ascii_whitespace() {
                i += 1;
            }
            if i < bytes.len() && (bytes[i] == b'"' || bytes[i] == b'\'') {
                let quote = bytes[i];
                let value_start = i + 1;
                let value_end = bytes[value_start..]
                    .iter()
                    .position(|&b| b == quote)
                    .map_or(bytes.len(), |p| value_start + p);
                value = decode_entities(truncate_chars(
                    &text[value_start..value_end],
                    MAX_ATTRIBUTE_LENGTH,
                ));
                i = (value_end + 1).min(bytes.len());
            } else {
                let value_start = i;
                while i < bytes.len() && !bytes[i].is_ascii_whitespace() && bytes[i] != b'>' {
                    i += 1;
                }
                value = decode_entities(truncate_chars(
                    &text[value_start..i],
                    MAX_ATTRIBUTE_LENGTH,
                ));
            }
        }
        // SECURITY: gestionnaires d'événements (onclick, onload...) jamais
        // conservés, même s'ils ne seraient de toute façon jamais exécutés.
        if name.starts_with("on") {
            continue;
        }
        // Premier attribut gagnant (comme en HTML), nombre limité.
        if attributes.len() < MAX_ATTRIBUTES && !attributes.iter().any(|(n, _)| *n == name) {
            attributes.push((name, value));
        }
    }
}

fn collapse_whitespace(text: &str) -> String {
    text.split_whitespace().collect::<Vec<_>>().join(" ")
}

/// Analyse une page complète.
pub fn parse(text: &str) -> Document {
    let bytes = text.as_bytes();
    let mut builder = Builder::new();
    let mut i = 0;

    while i < bytes.len() && !builder.full() {
        if bytes[i] != b'<' {
            let end = bytes[i..].iter().position(|&b| b == b'<').map_or(bytes.len(), |p| i + p);
            builder.text(&decode_entities(&text[i..end]));
            i = end;
            continue;
        }
        let rest = &bytes[i..];
        if rest.starts_with(b"<!--") {
            // Commentaire : ignoré jusqu'à "-->" (ou la fin du texte).
            i = find(&rest[4..], b"-->").map_or(bytes.len(), |p| i + 4 + p + 3);
        } else if rest.starts_with(b"<!") || rest.starts_with(b"<?") {
            // <!DOCTYPE ...>, <![CDATA[...]]>, <?xml ...?> : ignorés.
            i = rest.iter().position(|&b| b == b'>').map_or(bytes.len(), |p| i + p + 1);
        } else if rest.len() > 2 && rest[1] == b'/' && rest[2].is_ascii_alphabetic() {
            let name_start = i + 2;
            let mut name_end = name_start;
            while name_end < bytes.len() && is_name_byte(bytes[name_end]) {
                name_end += 1;
            }
            let tag = text[name_start..name_end].to_ascii_lowercase();
            builder.end(&tag);
            i = bytes[name_end..].iter().position(|&b| b == b'>').map_or(bytes.len(), |p| name_end + p + 1);
        } else if rest.len() > 1 && rest[1].is_ascii_alphabetic() {
            let (tag, attributes, after) = parse_start_tag(text, i);
            i = after;
            if is_raw_text(&tag) {
                // Contenu brut jusqu'à "</tag".
                let closing = format!("</{tag}");
                let content_end = find_ignore_case(&bytes[i..], closing.as_bytes())
                    .map_or(bytes.len(), |p| i + p);
                let content = &text[i..content_end];
                match tag.as_str() {
                    // SECURITY: le script n'est jamais conservé.
                    "script" => {}
                    "style" => builder.document.style_sheets.push(content.to_owned()),
                    "title" => {
                        if builder.document.title.is_empty() {
                            let title = collapse_whitespace(&decode_entities(content));
                            builder.document.title = title.chars().take(MAX_TITLE_CHARS).collect();
                        }
                    }
                    _ => {
                        builder.start(tag.clone(), attributes);
                        builder.text(&decode_entities(content));
                        builder.end(&tag);
                    }
                }
                i = bytes[content_end..]
                    .iter()
                    .position(|&b| b == b'>')
                    .map_or(bytes.len(), |p| content_end + p + 1);
            } else {
                builder.start(tag, attributes);
            }
        } else {
            builder.text("<");
            i += 1;
        }
    }
    builder.document
}

#[cfg(test)]
mod tests {
    use super::*;

    fn text_of(document: &Document) -> String {
        let mut out = String::new();
        for node in &document.nodes {
            if let NodeKind::Text(text) = &node.kind {
                out.push_str(text);
                out.push('|');
            }
        }
        out
    }

    fn tags(document: &Document) -> Vec<String> {
        (0..document.nodes.len()).filter_map(|id| document.tag(id).map(str::to_owned)).collect()
    }

    #[test]
    fn basic_tree() {
        let document = parse("<html><body><h1 class=t>Bonjour</h1><p>le <b>monde</b></p></body></html>");
        assert_eq!(tags(&document), ["html", "body", "h1", "p", "b"]);
        assert_eq!(text_of(&document), "Bonjour|le |monde|");
        assert_eq!(document.attribute(3, "class"), Some("t"));
    }

    #[test]
    fn script_is_dropped_style_and_title_kept() {
        let document = parse(
            "<title> Ma  page </title><script>alert('</p>')</script><style>p{color:red}</style><p>ok</p>",
        );
        assert_eq!(document.title, "Ma page");
        assert_eq!(document.style_sheets, ["p{color:red}"]);
        assert_eq!(text_of(&document), "ok|");
        assert!(!tags(&document).contains(&"script".to_owned()));
    }

    #[test]
    fn script_case_and_unclosed() {
        let document = parse("<SCRIPT>evil()</ScRiPt><p>a</p><script>jamais fermé <p>b</p>");
        assert_eq!(text_of(&document), "a|");
    }

    #[test]
    fn entities() {
        assert_eq!(decode_entities("a &amp; b &lt;c&gt; &eacute;t&#233; &#x41; &nope; &"), "a & b <c> été A &nope; &");
        assert_eq!(decode_entities("&#0; &#xD800; &#99999999;"), "\u{FFFD} \u{FFFD} \u{FFFD}");
    }

    #[test]
    fn attributes() {
        let document = parse(r#"<a HREF="/x?a=1&amp;b=2" title='t "q"' data-x=y checked>l</a>"#);
        assert_eq!(document.attribute(1, "href"), Some("/x?a=1&b=2"));
        assert_eq!(document.attribute(1, "title"), Some("t \"q\""));
        assert_eq!(document.attribute(1, "data-x"), Some("y"));
        assert_eq!(document.attribute(1, "checked"), Some(""));
    }

    #[test]
    fn event_handlers_are_dropped() {
        let document = parse(r#"<a href=/x onclick="vol()" ONMOUSEOVER='x' title=t>l</a><body onload=x>"#);
        assert_eq!(document.attribute(1, "onclick"), None);
        assert_eq!(document.attribute(1, "onmouseover"), None);
        assert_eq!(document.attribute(1, "title"), Some("t"));
        let body = (0..document.nodes.len()).find(|&id| document.tag(id) == Some("body"));
        assert_eq!(body.and_then(|id| document.attribute(id, "onload")), None);
    }

    #[test]
    fn implicit_closing() {
        let document = parse("<ul><li>a<li>b</ul><p>x<p>y<div>z</div>");
        let li: Vec<_> = (0..document.nodes.len()).filter(|&id| document.tag(id) == Some("li")).collect();
        assert_eq!(li.len(), 2);
        assert_eq!(document.nodes[li[1]].parent, document.nodes[li[0]].parent);
        let p: Vec<_> = (0..document.nodes.len()).filter(|&id| document.tag(id) == Some("p")).collect();
        assert_eq!(document.nodes[p[1]].parent, Some(ROOT));
    }

    #[test]
    fn comments_and_doctype() {
        let document = parse("<!DOCTYPE html><!-- <p>caché</p> --><p>vu</p><!-- jamais fermé");
        assert_eq!(text_of(&document), "vu|");
    }

    #[test]
    fn depth_is_limited() {
        let html = "<div>".repeat(100_000) + "fond";
        let document = parse(&html);
        let mut depth = 0;
        let mut id = document.nodes.len() - 1;
        while let Some(parent) = document.nodes[id].parent {
            depth += 1;
            id = parent;
        }
        assert!(depth <= MAX_DEPTH + 1, "profondeur {depth}");
        assert!(document.nodes.len() <= MAX_NODES);
    }

    #[test]
    fn node_count_is_limited() {
        let html = "<span>x</span>".repeat(MAX_NODES);
        let document = parse(&html);
        assert!(document.nodes.len() <= MAX_NODES);
    }

    #[test]
    fn latin1_fallback() {
        assert_eq!(decode(b"caf\xe9"), "café");
        assert_eq!(decode("café".as_bytes()), "café");
        assert_eq!(decode(b"\xEF\xBB\xBFok"), "ok");
    }

    #[test]
    fn broken_markup_never_panics() {
        for html in [
            "<", "<a", "<a href", "<a href=", "<a href=\"", "</", "</a", "<!--", "<!", "<?",
            "<p =x>", "<p a=1 a=2 /><", "<<<>>>", "&", "&#", "&#x;", "<title>", "<style>",
            "<script>", "<textarea>t", "<td><tr><table>", "</div></div></p>", "<é>",
        ] {
            let _ = parse(html);
        }
    }

    #[test]
    fn random_bytes_never_panic() {
        let mut state: u64 = 0x2545_F491_4F6C_DD1D;
        let alphabet = b"<>/=\"' &#;!-abpdivlscrt\n";
        for _ in 0..3_000 {
            let mut html = String::new();
            for _ in 0..(state % 200) {
                state ^= state << 13;
                state ^= state >> 7;
                state ^= state << 17;
                html.push(alphabet[(state % alphabet.len() as u64) as usize] as char);
            }
            state = state.wrapping_add(1);
            let _ = parse(&html);
        }
    }
}
