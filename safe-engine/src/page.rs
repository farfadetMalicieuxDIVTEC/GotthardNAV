//! Une page chargée dans le moteur : HTML analysé, styles, mise en page
//! (recalculée quand la largeur change) et position de défilement.

use crate::fonts::Fonts;
use crate::html::{self, Document};
use crate::layout::{self, Layout};
use crate::render;
use crate::style::{self, Style};

pub struct Frame {
    pub pixels: Vec<u8>,
    pub width: u32,
    pub height: u32,
    /// Défilement réellement appliqué (pixels CSS), borné à la page.
    pub scroll_y: u32,
    /// Hauteur de la page (pixels CSS).
    pub document_height: u32,
}

pub struct Page {
    document: Document,
    styles: Vec<Option<Style>>,
    layout: Option<Layout>,
    scroll_y: f32,
}

impl Page {
    /// `snapshot` : la page est une copie du DOM de la vue normale (mode
    /// lecture), où JavaScript était actif : le contenu de <noscript> n'y
    /// était pas affiché, il ne l'est pas ici non plus.
    pub fn load(bytes: &[u8], snapshot: bool) -> Page {
        let text = html::decode(bytes);
        let document = html::parse(&text);
        let mut styles = style::compute(&document);
        if snapshot {
            for (id, style) in styles.iter_mut().enumerate() {
                if document.tag(id) == Some("noscript") {
                    *style = None;
                }
            }
        }
        Page { document, styles, layout: None, scroll_y: 0.0 }
    }

    pub fn title(&self) -> &str {
        &self.document.title
    }

    fn layout_for(&mut self, fonts: &mut Fonts, width: f32) -> &Layout {
        let stale = self.layout.as_ref().is_none_or(|l| (l.width - width).abs() > 0.5);
        if stale {
            self.layout = Some(layout::layout(&self.document, &self.styles, fonts, width));
        }
        self.layout.as_ref().expect("mise en page calculée")
    }

    /// Dessine la zone visible. `width`/`height` en pixels, `scale` en
    /// pixels par pixel CSS, `scroll_y` en pixels CSS.
    pub fn render(&mut self, fonts: &mut Fonts, width: u32, height: u32, scroll_y: u32, scale: f32) -> Frame {
        let width = width.clamp(1, render::MAX_DIMENSION);
        let height = height.clamp(1, render::MAX_DIMENSION);
        let css_width = width as f32 / scale;
        let css_height = height as f32 / scale;
        let document_height = self.layout_for(fonts, css_width).height;
        let max_scroll = (document_height - css_height).max(0.0);
        self.scroll_y = (scroll_y as f32).min(max_scroll).floor();
        let layout = self.layout.as_ref().expect("mise en page calculée");
        let pixels = render::render(layout, fonts, width, height, self.scroll_y, scale);
        Frame {
            pixels,
            width,
            height,
            scroll_y: self.scroll_y as u32,
            document_height: document_height.ceil() as u32,
        }
    }

    /// Lien sous ce point de la zone visible (pixels CSS), s'il y en a un.
    pub fn link_at(&self, x: f32, y: f32) -> Option<&str> {
        self.layout.as_ref()?.link_at(x, y + self.scroll_y)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::layout::Item;

    fn texts(layout: &Layout) -> Vec<String> {
        layout
            .items
            .iter()
            .filter_map(|item| match item {
                Item::Text { text, .. } => Some(text.clone()),
                _ => None,
            })
            .collect()
    }

    fn laid_out(html_text: &str, width: f32) -> Layout {
        let page = Page::load(html_text.as_bytes(), false);
        let mut fonts = Fonts::new();
        layout::layout(&page.document, &page.styles, &mut fonts, width)
    }

    #[test]
    fn text_wraps_inside_width() {
        let words = "mot ".repeat(200);
        let layout = laid_out(&format!("<p>{words}</p>"), 300.0);
        let mut fonts = Fonts::new();
        for item in &layout.items {
            if let Item::Text { x, size, bold, text, .. } = item {
                let w = fonts.measure(text, *size, *bold);
                assert!(x + w <= 300.0 + 0.5, "dépasse : {x} + {w}");
            }
        }
        assert!(layout.height > 100.0);
    }

    #[test]
    fn hidden_content_is_not_drawn() {
        let layout = laid_out(
            "<p>vu</p><p style='display:none'>caché</p><script>x</script><div hidden>caché</div>",
            800.0,
        );
        assert_eq!(texts(&layout), ["vu"]);
    }

    #[test]
    fn links_are_found() {
        let page_html = "<p>avant <a href='/suite'>le lien</a> après</p>";
        let mut page = Page::load(page_html.as_bytes(), false);
        let mut fonts = Fonts::new();
        page.render(&mut fonts, 800, 600, 0, 1.0);
        let layout = page.layout.as_ref().unwrap();
        let link = &layout.links[0];
        assert_eq!(layout.hrefs[link.href], "/suite");
        assert_eq!(page.link_at(link.x + 1.0, link.y + 1.0), Some("/suite"));
        assert_eq!(page.link_at(0.0, 500.0), None);
    }

    #[test]
    fn noscript_hidden_only_in_snapshots() {
        let page_html = "<p>texte</p><noscript><p>sans JavaScript</p></noscript>";
        let mut fonts = Fonts::new();
        let texts = |page: &mut Page, fonts: &mut Fonts| -> String {
            page.render(fonts, 400, 300, 0, 1.0);
            page.layout
                .as_ref()
                .unwrap()
                .items
                .iter()
                .filter_map(|item| match item {
                    Item::Text { text, .. } => Some(text.clone()),
                    _ => None,
                })
                .collect::<Vec<_>>()
                .join("|")
        };
        let mut downloaded = Page::load(page_html.as_bytes(), false);
        assert_eq!(texts(&mut downloaded, &mut fonts), "texte|sans JavaScript");
        let mut snapshot = Page::load(page_html.as_bytes(), true);
        assert_eq!(texts(&mut snapshot, &mut fonts), "texte");
    }

    #[test]
    fn password_is_never_drawn() {
        for kind in ["password", "PASSWORD", "Password"] {
            let layout = laid_out(&format!("<input type={kind} value=secret placeholder=Code>"), 800.0);
            assert_eq!(texts(&layout), ["Code"], "type={kind}");
        }
        assert_eq!(texts(&laid_out("<input type=text value=visible>", 800.0)), ["visible"]);
    }

    /// Format écrit par le core pour le mode lecture (core/snapshot_writer.cc).
    #[test]
    fn snapshot_from_core_is_readable() {
        let page_html = "<html><head><title>L&quot;été</title><style>.n > b, .n { color: red }</style></head>\
            <body><p class=\"n\">a &lt;b&gt; &amp; c<br><a href=\"https://example.ch/?a=1&amp;b=2\">lien</a></p>\
            <textarea></textarea><img alt=\"Un lac\"><input type=\"submit\" value=\"OK\"></body></html>";
        let mut page = Page::load(page_html.as_bytes(), true);
        let mut fonts = Fonts::new();
        page.render(&mut fonts, 800, 600, 0, 1.0);
        assert_eq!(page.title(), "L\"été");
        let layout = page.layout.as_ref().unwrap();
        assert_eq!(texts(layout), ["a <b> & c", "lien", "[image : Un lac] [ OK ]"]);
        assert_eq!(layout.hrefs, ["https://example.ch/?a=1&b=2"]);
    }

    #[test]
    fn javascript_links_are_not_clickable() {
        let mut page = Page::load(b"<a href='javascript:vol()'>piege</a> <a href='/ok'>ok</a>", false);
        let mut fonts = Fonts::new();
        page.render(&mut fonts, 400, 300, 0, 1.0);
        let layout = page.layout.as_ref().unwrap();
        assert_eq!(layout.hrefs, vec!["/ok".to_owned()]);
    }

    #[test]
    fn long_link_over_many_lines_shares_its_address() {
        // Un lien de 8 Ko sur ~200 000 lignes : l'adresse n'est stockée
        // qu'une fois (avant : une copie par ligne, environ 1,6 Go).
        let href = "h".repeat(8000);
        let page_html = format!("<a href='{href}'>{}</a>", "mot ".repeat(200_000));
        let mut page = Page::load(page_html.as_bytes(), false);
        let mut fonts = Fonts::new();
        page.render(&mut fonts, 60, 100, 0, 1.0);
        let layout = page.layout.as_ref().unwrap();
        assert_eq!(layout.hrefs.len(), 1);
        assert!(layout.links.len() > 1000);
        assert_eq!(page.link_at(1.0, 1.0).map(str::len), Some(8000));
    }

    #[test]
    fn lists_have_markers() {
        let layout = laid_out("<ol><li>a<li>b</ol><ul><li>c</ul>", 800.0);
        let all = texts(&layout);
        assert!(all.contains(&"1.".to_owned()) && all.contains(&"2.".to_owned()) && all.contains(&"•".to_owned()));
    }

    #[test]
    fn render_produces_expected_size_and_background() {
        let mut page = Page::load(b"<body style='background:#102030'><p>x</p></body>", false);
        let mut fonts = Fonts::new();
        let frame = page.render(&mut fonts, 200, 100, 0, 1.0);
        assert_eq!(frame.pixels.len(), 200 * 100 * 4);
        assert_eq!(&frame.pixels[..4], &[0x30, 0x20, 0x10, 255]);
    }

    #[test]
    fn scroll_is_clamped() {
        let mut page = Page::load(b"<p>court</p>", false);
        let mut fonts = Fonts::new();
        let frame = page.render(&mut fonts, 400, 300, 50_000, 1.0);
        assert_eq!(frame.scroll_y, 0);
    }

    #[test]
    fn hostile_pages_do_not_explode() {
        let mut fonts = Fonts::new();
        let pages = [
            "<div>".repeat(50_000),
            "<br>".repeat(100_000),
            format!("<p style='font-size:999999px;margin:-99999px;padding:99999px'>{}</p>", "x".repeat(10_000)),
            format!("<pre>{}</pre>", "a\tb\n".repeat(20_000)),
            format!("<a href='{}'>x</a>", "y".repeat(100_000)),
            "<ul>".repeat(300) + &"<li>x".repeat(300),
            "<table><tr><td>".repeat(1000),
        ];
        for page_html in pages {
            let mut page = Page::load(page_html.as_bytes(), false);
            let frame = page.render(&mut fonts, 800, 600, 0, 2.0);
            assert_eq!(frame.pixels.len(), 800 * 600 * 4);
        }
    }

    #[test]
    fn random_pages_never_panic() {
        let mut fonts = Fonts::new();
        let mut state: u64 = 0xDEAD_BEEF_CAFE_F00D;
        let pieces = [
            "<p>", "</p>", "<div style='margin:3px;color:red'>", "</div>", "<a href=x>", "</a>", "<b>",
            "texte ", "<br>", "<li>", "<ul>", "<h1>", "<style>p{font-size:3em}</style>", "<img alt=i>",
            "<input placeholder=p>", "<pre>a\n b</pre>", "<table><tr><td>c", "&amp;", "<hr>",
        ];
        for _ in 0..300 {
            let mut page_html = String::new();
            for _ in 0..40 {
                state ^= state << 13;
                state ^= state >> 7;
                state ^= state << 17;
                page_html.push_str(pieces[(state % pieces.len() as u64) as usize]);
            }
            let mut page = Page::load(page_html.as_bytes(), false);
            page.render(&mut fonts, 320, 240, (state % 500) as u32, 1.5);
        }
    }

    /// Rend une page d'exemple dans un fichier BMP, pour la vérifier à l'œil
    /// (dossier temporaire de Windows : gotthard-sample-page.bmp).
    #[test]
    fn sample_page_to_bmp() {
        let sample = r#"<html><head><title>Exemple</title>
            <style>body { max-width: 640px; margin: 0 auto; padding: 16px; font-size: 16px }
                   .note { background: #fff3cd; padding: 8px } h1 { color: #c8102e }</style></head>
            <body><h1>gotthard — vue sûre</h1>
            <p>Ce texte est rendu par le <b>safe-engine</b>, sans JavaScript, avec une
            <a href="https://example.ch/">police intégrée</a>. Les accents : éèàçö ÄÖÜ ß €.</p>
            <ul><li>Premier point</li><li>Deuxième point, un peu plus long pour voir le retour à la ligne automatique dans une liste</li></ul>
            <ol><li>Un</li><li>Deux</li></ol>
            <p class="note">Une note avec un fond coloré.</p>
            <script>document.body.innerHTML = 'piraté'</script>
            <hr><p style="text-align:center">Centré · <input placeholder="Rechercher"> <img alt="logo"></p>
            <pre>code   préformaté
    indenté</pre></body></html>"#;
        let mut page = Page::load(sample.as_bytes(), false);
        let mut fonts = Fonts::new();
        let frame = page.render(&mut fonts, 800, 700, 0, 1.0);
        assert_eq!(page.title(), "Exemple");

        let mut bmp = Vec::new();
        let size = 54 + frame.pixels.len() as u32;
        bmp.extend_from_slice(b"BM");
        bmp.extend_from_slice(&size.to_le_bytes());
        bmp.extend_from_slice(&[0; 4]);
        bmp.extend_from_slice(&54u32.to_le_bytes());
        bmp.extend_from_slice(&40u32.to_le_bytes());
        bmp.extend_from_slice(&(frame.width as i32).to_le_bytes());
        bmp.extend_from_slice(&(-(frame.height as i32)).to_le_bytes()); // de haut en bas
        bmp.extend_from_slice(&1u16.to_le_bytes());
        bmp.extend_from_slice(&32u16.to_le_bytes());
        bmp.extend_from_slice(&[0; 24]);
        bmp.extend_from_slice(&frame.pixels);
        let path = std::env::temp_dir().join("gotthard-sample-page.bmp");
        std::fs::write(&path, bmp).unwrap();
    }
}
