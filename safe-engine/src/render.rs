//! Dessin d'une partie de la page (la zone visible) dans une image BGRA.

use crate::css::Color;
use crate::fonts::Fonts;
use crate::layout::{Item, Layout};

/// Dimension maximale de l'image (pixels).
pub const MAX_DIMENSION: u32 = 4096;

struct Canvas {
    width: usize,
    height: usize,
    pixels: Vec<u8>, // B, G, R, A
}

impl Canvas {
    fn new(width: u32, height: u32, background: Color) -> Canvas {
        let (width, height) = (width as usize, height as usize);
        let mut pixels = vec![255u8; width * height * 4];
        for pixel in pixels.chunks_exact_mut(4) {
            pixel.copy_from_slice(&[background[2], background[1], background[0], 255]);
        }
        Canvas { width, height, pixels }
    }

    /// Mélange `color` au pixel (x, y) avec une opacité `alpha` (0-255).
    fn blend(&mut self, x: usize, y: usize, color: Color, alpha: u32) {
        let alpha = alpha * u32::from(color[3]) / 255;
        if alpha == 0 {
            return;
        }
        let index = (y * self.width + x) * 4;
        let pixel = &mut self.pixels[index..index + 4];
        for (channel, source) in [(0, color[2]), (1, color[1]), (2, color[0])] {
            let destination = u32::from(pixel[channel]);
            pixel[channel] = ((u32::from(source) * alpha + destination * (255 - alpha)) / 255) as u8;
        }
    }

    fn fill(&mut self, x: f32, y: f32, w: f32, h: f32, color: Color) {
        if !(x.is_finite() && y.is_finite() && w.is_finite() && h.is_finite()) || w <= 0.0 || h <= 0.0 {
            return;
        }
        let clamp_x = |v: f32| v.round().clamp(0.0, self.width as f32) as usize;
        let clamp_y = |v: f32| v.round().clamp(0.0, self.height as f32) as usize;
        let (x0, y0) = (clamp_x(x), clamp_y(y));
        // Au moins 1 pixel pour les traits fins (soulignement, filets).
        let x1 = clamp_x(x + w).max((x0 + 1).min(self.width));
        let y1 = clamp_y(y + h).max((y0 + 1).min(self.height));
        for row in y0..y1 {
            for column in x0..x1 {
                self.blend(column, row, color, 255);
            }
        }
    }

    fn text(&mut self, fonts: &mut Fonts, x: f32, baseline: f32, size: f32, bold: bool, color: Color, text: &str) {
        let mut pen = x;
        for c in text.chars() {
            if pen > self.width as f32 {
                break;
            }
            let glyph = fonts.glyph(c, size, bold);
            let metrics = glyph.metrics;
            let left = (pen + metrics.xmin as f32).round() as i64;
            let top = (baseline - metrics.height as f32 - metrics.ymin as f32).round() as i64;
            pen += metrics.advance_width;
            if metrics.width == 0 || metrics.height == 0 {
                continue;
            }
            for row in 0..metrics.height {
                let py = top + row as i64;
                if py < 0 || py >= self.height as i64 {
                    continue;
                }
                for column in 0..metrics.width {
                    let px = left + column as i64;
                    if px < 0 || px >= self.width as i64 {
                        continue;
                    }
                    let coverage = glyph.coverage[row * metrics.width + column];
                    if coverage > 0 {
                        // `glyph` emprunte `fonts`, pas le canevas : pas de conflit.
                        let index = (py as usize * self.width + px as usize) * 4;
                        let pixel = &mut self.pixels[index..index + 4];
                        let alpha = u32::from(coverage) * u32::from(color[3]) / 255;
                        for (channel, source) in [(0, color[2]), (1, color[1]), (2, color[0])] {
                            let destination = u32::from(pixel[channel]);
                            pixel[channel] = ((u32::from(source) * alpha + destination * (255 - alpha)) / 255) as u8;
                        }
                    }
                }
            }
        }
    }
}

/// Image `width` x `height` (pixels) de la page défilée de `scroll_y`
/// (pixels CSS), avec `scale` pixels par pixel CSS.
pub fn render(layout: &Layout, fonts: &mut Fonts, width: u32, height: u32, scroll_y: f32, scale: f32) -> Vec<u8> {
    let width = width.clamp(1, MAX_DIMENSION);
    let height = height.clamp(1, MAX_DIMENSION);
    let mut canvas = Canvas::new(width, height, layout.background);
    let visible_top = scroll_y;
    let visible_bottom = scroll_y + height as f32 / scale;

    for item in &layout.items {
        match item {
            Item::Rect { x, y, w, h, color } => {
                if y + h < visible_top || *y > visible_bottom {
                    continue;
                }
                canvas.fill(x * scale, (y - visible_top) * scale, w * scale, h * scale, *color);
            }
            Item::Text { x, baseline, size, bold, color, text } => {
                if baseline + size < visible_top || baseline - size * 1.5 > visible_bottom {
                    continue;
                }
                canvas.text(fonts, x * scale, (baseline - visible_top) * scale, size * scale, *bold, *color, text);
            }
        }
    }
    canvas.pixels
}
