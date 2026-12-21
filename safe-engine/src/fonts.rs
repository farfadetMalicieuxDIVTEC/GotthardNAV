//! Polices intégrées à l'exécutable (le moteur ne peut lire aucun fichier).
//! Noto Sans normal et gras, licence SIL OFL 1.1 (fonts/OFL.txt).

use std::collections::HashMap;

use fontdue::{Font, FontSettings, Metrics};

static REGULAR: &[u8] = include_bytes!("../fonts/NotoSans-Regular.ttf");
static BOLD: &[u8] = include_bytes!("../fonts/NotoSans-Bold.ttf");

/// Nombre maximal de lettres dessinées gardées en mémoire.
const MAX_CACHED_GLYPHS: usize = 4096;

/// Clé de cache : caractère, taille (en 1/8 de pixel), gras.
type Key = (char, u32, bool);

fn key(c: char, size: f32, bold: bool) -> Key {
    (c, (size * 8.0).round() as u32, bold)
}

pub struct Glyph {
    pub metrics: Metrics,
    pub coverage: Vec<u8>,
}

pub struct Fonts {
    regular: Font,
    bold: Font,
    advances: HashMap<Key, f32>,
    glyphs: HashMap<Key, Glyph>,
}

impl Fonts {
    pub fn new() -> Fonts {
        // Les polices sont dans l'exécutable : une erreur ici est un bug de
        // compilation, pas une donnée venant du web.
        let load = |bytes| Font::from_bytes(bytes, FontSettings::default()).expect("police intégrée");
        Fonts { regular: load(REGULAR), bold: load(BOLD), advances: HashMap::new(), glyphs: HashMap::new() }
    }

    fn font(&self, bold: bool) -> &Font {
        if bold { &self.bold } else { &self.regular }
    }

    /// Avance horizontale d'un caractère (pixels).
    pub fn advance(&mut self, c: char, size: f32, bold: bool) -> f32 {
        let k = key(c, size, bold);
        if let Some(&advance) = self.advances.get(&k) {
            return advance;
        }
        let advance = self.font(bold).metrics(c, size).advance_width;
        if self.advances.len() > 65_536 {
            self.advances.clear();
        }
        self.advances.insert(k, advance);
        advance
    }

    /// Largeur d'un texte (pixels).
    pub fn measure(&mut self, text: &str, size: f32, bold: bool) -> f32 {
        text.chars().map(|c| self.advance(c, size, bold)).sum()
    }

    /// Distance entre la ligne de base et le haut des lettres (pixels).
    pub fn ascent(&self, size: f32, bold: bool) -> f32 {
        self.font(bold)
            .horizontal_line_metrics(size)
            .map_or(size * 0.8, |metrics| metrics.ascent)
    }

    /// Lettre dessinée (niveaux de couverture 0-255).
    pub fn glyph(&mut self, c: char, size: f32, bold: bool) -> &Glyph {
        let k = key(c, size, bold);
        if !self.glyphs.contains_key(&k) {
            if self.glyphs.len() >= MAX_CACHED_GLYPHS {
                self.glyphs.clear();
            }
            let (metrics, coverage) = self.font(bold).rasterize(c, size);
            self.glyphs.insert(k, Glyph { metrics, coverage });
        }
        &self.glyphs[&k]
    }
}

impl Default for Fonts {
    fn default() -> Self {
        Self::new()
    }
}
