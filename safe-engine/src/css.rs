//! CSS de base : feuilles <style> et attributs style="".
//!
//! Sélecteurs gérés : balise, .classe, #id, leurs combinaisons, et les
//! descendants ("nav a"). Tout sélecteur non géré (":hover", "[attr]", "+"...)
//! est ignoré en entier, pour ne jamais appliquer une règle au mauvais endroit.
//! Les règles @ (@media, @import, @font-face...) sont ignorées : aucune
//! ressource externe n'est jamais chargée.

/// Nombre maximal de règles retenues pour une page.
pub const MAX_RULES: usize = 20_000;
/// Nombre maximal de déclarations dans un bloc.
pub const MAX_DECLARATIONS: usize = 256;

pub type Color = [u8; 4]; // R, G, B, A

#[derive(Debug, Clone, PartialEq)]
pub struct Compound {
    pub tag: Option<String>,
    pub id: Option<String>,
    pub classes: Vec<String>,
}

#[derive(Debug, Clone)]
pub struct Selector {
    /// Ancêtres puis sujet (le dernier élément est l'élément ciblé).
    pub parts: Vec<Compound>,
    pub specificity: (u32, u32, u32),
}

#[derive(Debug, Clone, PartialEq)]
pub struct Declaration {
    pub name: String,
    pub value: String,
}

#[derive(Debug, Clone)]
pub struct Rule {
    pub selectors: Vec<Selector>,
    pub declarations: Vec<Declaration>,
}

fn strip_comments(text: &str) -> String {
    let mut out = String::with_capacity(text.len());
    let mut rest = text;
    while let Some(start) = rest.find("/*") {
        out.push_str(&rest[..start]);
        match rest[start + 2..].find("*/") {
            Some(end) => rest = &rest[start + 2 + end + 2..],
            None => return out,
        }
    }
    out.push_str(rest);
    out
}

/// Position du '}' qui ferme le bloc ouvert juste avant `text` (blocs
/// imbriqués comptés). Retourne la longueur du texte si non fermé.
fn block_end(text: &str) -> usize {
    let mut depth = 1usize;
    for (index, byte) in text.bytes().enumerate() {
        match byte {
            b'{' => depth += 1,
            b'}' => {
                depth -= 1;
                if depth == 0 {
                    return index;
                }
            }
            _ => {}
        }
    }
    text.len()
}

fn parse_compound(text: &str) -> Option<Compound> {
    let mut compound = Compound { tag: None, id: None, classes: Vec::new() };
    let bytes = text.as_bytes();
    let mut i = 0;
    let is_ident = |b: u8| b.is_ascii_alphanumeric() || b == b'-' || b == b'_' || b >= 0x80;

    if i < bytes.len() && bytes[i] == b'*' {
        i += 1;
    } else {
        let start = i;
        while i < bytes.len() && is_ident(bytes[i]) {
            i += 1;
        }
        if i > start {
            compound.tag = Some(text[start..i].to_ascii_lowercase());
        }
    }
    while i < bytes.len() {
        let marker = bytes[i];
        if marker == b':' {
            // Seules les pseudo-classes de lien sont acceptées (un lien est
            // toujours « non visité » : aucun historique n'est partagé).
            let rest = &text[i..];
            if rest.starts_with(":link") {
                i += 5;
                continue;
            }
            return None;
        }
        if marker != b'.' && marker != b'#' {
            return None; // [attr], ::before... : non géré
        }
        i += 1;
        let start = i;
        while i < bytes.len() && is_ident(bytes[i]) {
            i += 1;
        }
        if i == start {
            return None;
        }
        let name = text[start..i].to_owned();
        if marker == b'.' {
            compound.classes.push(name);
        } else if compound.id.is_none() {
            compound.id = Some(name);
        } else {
            return None;
        }
    }
    if compound.tag.is_none() && compound.id.is_none() && compound.classes.is_empty() && text != "*" {
        return None;
    }
    Some(compound)
}

pub fn parse_selector(text: &str) -> Option<Selector> {
    if text.contains(['+', '~', '[', '|']) {
        return None;
    }
    // L'enfant direct (">") est traité comme un descendant (approximation).
    let spaced = text.replace('>', " ");
    let mut parts = Vec::new();
    for token in spaced.split_whitespace() {
        parts.push(parse_compound(token)?);
    }
    if parts.is_empty() || parts.len() > 32 {
        return None;
    }
    let mut specificity = (0, 0, 0);
    for part in &parts {
        specificity.0 += u32::from(part.id.is_some());
        specificity.1 += part.classes.len() as u32;
        specificity.2 += u32::from(part.tag.is_some());
    }
    Some(Selector { parts, specificity })
}

pub fn parse_declarations(text: &str) -> Vec<Declaration> {
    let text = strip_comments(text);
    let mut declarations = Vec::new();
    for item in text.split(';').take(MAX_DECLARATIONS) {
        let Some((name, value)) = item.split_once(':') else {
            continue;
        };
        let name = name.trim().to_ascii_lowercase();
        let mut value = value.trim();
        if let Some(position) = value.to_ascii_lowercase().find("!important") {
            value = value[..position].trim();
        }
        if !name.is_empty() && !value.is_empty() {
            declarations.push(Declaration { name, value: value.to_owned() });
        }
    }
    declarations
}

/// Ajoute les règles de `text` à `rules`.
pub fn parse_stylesheet(text: &str, rules: &mut Vec<Rule>) {
    let text = strip_comments(text);
    let mut rest = text.as_str();
    while !rest.trim_start().is_empty() && rules.len() < MAX_RULES {
        rest = rest.trim_start();
        let Some(open) = rest.find('{') else {
            return;
        };
        if rest.starts_with('@') {
            // Règle @ : ";" (ex. @import ...;) ou bloc { ... } ignoré en entier.
            match rest.find(';') {
                Some(semicolon) if semicolon < open => rest = &rest[semicolon + 1..],
                _ => {
                    let end = open + 1 + block_end(&rest[open + 1..]);
                    rest = rest.get(end + 1..).unwrap_or("");
                }
            }
            continue;
        }
        let prelude = &rest[..open];
        let body_end = open + 1 + block_end(&rest[open + 1..]);
        let body = &rest[open + 1..body_end];
        rest = rest.get(body_end + 1..).unwrap_or("");

        let selectors: Vec<Selector> = prelude.split(',').filter_map(|s| parse_selector(s.trim())).collect();
        if selectors.is_empty() {
            continue;
        }
        let declarations = parse_declarations(body);
        if !declarations.is_empty() {
            rules.push(Rule { selectors, declarations });
        }
    }
}

fn named_color(name: &str) -> Option<Color> {
    let rgb = |r, g, b| [r, g, b, 255];
    Some(match name {
        "black" => rgb(0, 0, 0),
        "white" => rgb(255, 255, 255),
        "red" => rgb(255, 0, 0),
        "green" => rgb(0, 128, 0),
        "blue" => rgb(0, 0, 255),
        "yellow" => rgb(255, 255, 0),
        "orange" => rgb(255, 165, 0),
        "purple" => rgb(128, 0, 128),
        "gray" | "grey" => rgb(128, 128, 128),
        "silver" => rgb(192, 192, 192),
        "maroon" => rgb(128, 0, 0),
        "navy" => rgb(0, 0, 128),
        "teal" => rgb(0, 128, 128),
        "olive" => rgb(128, 128, 0),
        "lime" => rgb(0, 255, 0),
        "aqua" | "cyan" => rgb(0, 255, 255),
        "fuchsia" | "magenta" => rgb(255, 0, 255),
        "darkgray" | "darkgrey" => rgb(169, 169, 169),
        "lightgray" | "lightgrey" => rgb(211, 211, 211),
        "dimgray" | "dimgrey" => rgb(105, 105, 105),
        "whitesmoke" => rgb(245, 245, 245),
        "gainsboro" => rgb(220, 220, 220),
        "darkblue" => rgb(0, 0, 139),
        "darkred" => rgb(139, 0, 0),
        "darkgreen" => rgb(0, 100, 0),
        "brown" => rgb(165, 42, 42),
        "pink" => rgb(255, 192, 203),
        "beige" => rgb(245, 245, 220),
        "ivory" => rgb(255, 255, 240),
        "steelblue" => rgb(70, 130, 180),
        "royalblue" => rgb(65, 105, 225),
        "crimson" => rgb(220, 20, 60),
        "gold" => rgb(255, 215, 0),
        "transparent" => [0, 0, 0, 0],
        _ => return None,
    })
}

fn hex_digit(byte: u8) -> Option<u8> {
    (byte as char).to_digit(16).map(|d| d as u8)
}

pub fn parse_color(value: &str) -> Option<Color> {
    let value = value.trim().to_ascii_lowercase();
    if let Some(hex) = value.strip_prefix('#') {
        let digits: Option<Vec<u8>> = hex.bytes().map(hex_digit).collect();
        let d = digits?;
        return match d.len() {
            3 => Some([d[0] * 17, d[1] * 17, d[2] * 17, 255]),
            4 => Some([d[0] * 17, d[1] * 17, d[2] * 17, d[3] * 17]),
            6 => Some([d[0] * 16 + d[1], d[2] * 16 + d[3], d[4] * 16 + d[5], 255]),
            8 => Some([d[0] * 16 + d[1], d[2] * 16 + d[3], d[4] * 16 + d[5], d[6] * 16 + d[7]]),
            _ => None,
        };
    }
    if let Some(inner) = value
        .strip_prefix("rgba(")
        .or_else(|| value.strip_prefix("rgb("))
        .and_then(|v| v.strip_suffix(')'))
    {
        let parts: Vec<&str> = inner
            .split([',', ' ', '/'])
            .map(str::trim)
            .filter(|p| !p.is_empty())
            .collect();
        if parts.len() != 3 && parts.len() != 4 {
            return None;
        }
        let channel = |p: &str| -> Option<u8> {
            if let Some(percent) = p.strip_suffix('%') {
                let v: f32 = percent.parse().ok()?;
                Some((v.clamp(0.0, 100.0) * 2.55).round() as u8)
            } else {
                let v: f32 = p.parse().ok()?;
                Some(v.clamp(0.0, 255.0).round() as u8)
            }
        };
        let alpha = match parts.get(3) {
            Some(p) => {
                let v: f32 = match p.strip_suffix('%') {
                    Some(percent) => percent.parse::<f32>().ok()? / 100.0,
                    None => p.parse().ok()?,
                };
                (v.clamp(0.0, 1.0) * 255.0).round() as u8
            }
            None => 255,
        };
        return Some([channel(parts[0])?, channel(parts[1])?, channel(parts[2])?, alpha]);
    }
    named_color(&value)
}

/// Longueur CSS en pixels CSS. `percent_of` : base des pourcentages (None :
/// pourcentage refusé). Les valeurs absurdes sont refusées.
pub fn parse_length(value: &str, font_size: f32, percent_of: Option<f32>) -> Option<f32> {
    let value = value.trim().to_ascii_lowercase();
    if value == "0" {
        return Some(0.0);
    }
    let number_end = value
        .find(|c: char| !(c.is_ascii_digit() || c == '.' || c == '-' || c == '+'))
        .unwrap_or(value.len());
    let number: f32 = value[..number_end].parse().ok()?;
    if !number.is_finite() {
        return None;
    }
    let pixels = match &value[number_end..] {
        "px" => number,
        "em" => number * font_size,
        "rem" => number * 16.0,
        "pt" => number * 4.0 / 3.0,
        "%" => number / 100.0 * percent_of?,
        "vw" | "vh" | "ch" | "ex" => number * font_size * 0.5,
        _ => return None,
    };
    (pixels.abs() <= 100_000.0).then_some(pixels)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn colors() {
        assert_eq!(parse_color("#fff"), Some([255, 255, 255, 255]));
        assert_eq!(parse_color("#1A2b3C"), Some([26, 43, 60, 255]));
        assert_eq!(parse_color("rgb(1, 2, 3)"), Some([1, 2, 3, 255]));
        assert_eq!(parse_color("rgba(1,2,3,0.5)"), Some([1, 2, 3, 128]));
        assert_eq!(parse_color("rgb(10 20 30 / 50%)"), Some([10, 20, 30, 128]));
        assert_eq!(parse_color("Red"), Some([255, 0, 0, 255]));
        assert_eq!(parse_color("#ggg"), None);
        assert_eq!(parse_color("rgb(1,2)"), None);
        assert_eq!(parse_color("url(javascript:x)"), None);
    }

    #[test]
    fn lengths() {
        assert_eq!(parse_length("12px", 16.0, None), Some(12.0));
        assert_eq!(parse_length("1.5em", 10.0, None), Some(15.0));
        assert_eq!(parse_length("50%", 16.0, Some(200.0)), Some(100.0));
        assert_eq!(parse_length("50%", 16.0, None), None);
        assert_eq!(parse_length("0", 16.0, None), Some(0.0));
        assert_eq!(parse_length("1e9px", 16.0, None), None);
        assert_eq!(parse_length("auto", 16.0, None), None);
    }

    #[test]
    fn selectors() {
        let s = parse_selector("div.a.b#c").unwrap();
        assert_eq!(s.specificity, (1, 2, 1));
        let s = parse_selector("nav > ul a").unwrap();
        assert_eq!(s.parts.len(), 3);
        assert!(parse_selector("a:hover").is_none());
        assert!(parse_selector("a:link").is_some());
        assert!(parse_selector("input[type=text]").is_none());
        assert!(parse_selector("h1 + p").is_none());
        assert!(parse_selector("p::before").is_none());
        assert!(parse_selector("").is_none());
    }

    #[test]
    fn stylesheet() {
        let mut rules = Vec::new();
        parse_stylesheet(
            "/* c */ @import url(x.css); @media (max-width: 1px) { p { color: red } }
             h1, .t { color: blue !important; font-size: 2em } a:hover { color: red }
             p { } div { margin: 0",
            &mut rules,
        );
        assert_eq!(rules.len(), 2);
        assert_eq!(rules[0].selectors.len(), 2);
        assert_eq!(rules[0].declarations[0], Declaration { name: "color".into(), value: "blue".into() });
        assert_eq!(rules[1].declarations[0].name, "margin");
    }

    #[test]
    fn garbage_never_panics() {
        let mut rules = Vec::new();
        for text in ["{", "}", "@", "@media {", "a{b", "a{b:}", "/*", "::{x:y}", "{{{}}}", "é{é:é}"] {
            parse_stylesheet(text, &mut rules);
            let _ = parse_declarations(text);
            let _ = parse_color(text);
            let _ = parse_length(text, 16.0, Some(1.0));
        }
    }
}
