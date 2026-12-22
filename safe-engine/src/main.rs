//! gotthard-safe.exe : le moteur « mode sûr ».
//!
//! Lancé par le core (core/sandbox_launcher.cc) dans une sandbox : il reçoit
//! les messages sur son entrée standard et répond sur sa sortie standard.
//! Pas de fenêtre, pas de console. Messages : shared/safe_engine_ipc.md.

#![windows_subsystem = "windows"]

use std::io;
use std::process::ExitCode;

use gotthard_safe::fonts::Fonts;
use gotthard_safe::ipc::{self, IpcError, Message};
use gotthard_safe::page::Page;
use gotthard_safe::render::MAX_DIMENSION;
use serde_json::json;

/// Code de sortie quand le core envoie un message invalide.
const EXIT_PROTOCOL_ERROR: u8 = 2;

/// Pile du fil de travail : l'arbre d'une page peut être profond (limité à
/// html::MAX_DEPTH, mais la mise en page est récursive).
const WORKER_STACK_SIZE: usize = 32 * 1024 * 1024;

enum Next {
    Continue,
    Stop,
}

struct Engine {
    fonts: Fonts,
    page: Option<Page>,
}

/// Entier du message, compris dans [min, max].
fn bounded(message: &Message, name: &str, min: u64, max: u64) -> Result<u32, IpcError> {
    let value = message.get_u64(name)?;
    if value < min || value > max {
        return Err(IpcError::InvalidFields);
    }
    Ok(value as u32)
}

impl Engine {
    fn handle(&mut self, message: &Message, output: &mut impl io::Write) -> Result<Next, IpcError> {
        match message.kind.as_str() {
            "ping" => {
                message.expect_fields(&["id"])?;
                let id = message.get_u64("id")?;
                ipc::write_message(output, &json!({"type": "pong", "id": id}), &[])?;
            }
            "load" => {
                // Le HTML de la page est dans les données binaires.
                // snapshot : copie du DOM de la vue normale (mode lecture).
                message.expect_fields(&["snapshot"])?;
                let snapshot = message.get_bool("snapshot")?;
                let page = Page::load(&message.binary, snapshot);
                let title = page.title().to_owned();
                self.page = Some(page);
                ipc::write_message(output, &json!({"type": "loaded", "title": title}), &[])?;
            }
            "render" => {
                message.expect_fields(&["width", "height", "scroll_y", "scale"])?;
                let width = bounded(message, "width", 1, u64::from(MAX_DIMENSION))?;
                let height = bounded(message, "height", 1, u64::from(MAX_DIMENSION))?;
                let scroll_y = bounded(message, "scroll_y", 0, 10_000_000)?;
                // Échelle en pourcents (100 = 1 pixel par pixel CSS).
                let scale = bounded(message, "scale", 50, 400)? as f32 / 100.0;
                let page = self.page.as_mut().ok_or(IpcError::InvalidFields)?;
                let frame = page.render(&mut self.fonts, width, height, scroll_y, scale);
                let header = json!({
                    "type": "frame",
                    "width": frame.width,
                    "height": frame.height,
                    "scroll_y": frame.scroll_y,
                    "document_height": frame.document_height,
                });
                ipc::write_message(output, &header, &frame.pixels)?;
            }
            "click" => {
                // Position dans la zone visible, en pixels CSS.
                message.expect_fields(&["x", "y"])?;
                let x = bounded(message, "x", 0, 100_000)? as f32;
                let y = bounded(message, "y", 0, 100_000)? as f32;
                let page = self.page.as_ref().ok_or(IpcError::InvalidFields)?;
                // Le lien tel qu'écrit dans la page : c'est le core qui le
                // complète (liens relatifs) et décide s'il est acceptable.
                if let Some(href) = page.link_at(x, y) {
                    ipc::write_message(output, &json!({"type": "navigate_request", "href": href}), &[])?;
                }
            }
            "shutdown" => {
                message.expect_fields(&[])?;
                return Ok(Next::Stop);
            }
            // SECURITY: type inconnu = erreur, jamais ignoré en silence.
            _ => return Err(IpcError::InvalidFields),
        }
        Ok(Next::Continue)
    }
}

fn run() -> ExitCode {
    let mut input = io::stdin().lock();
    let mut output = io::stdout().lock();
    let mut engine = Engine { fonts: Fonts::new(), page: None };

    let ready = json!({"type": "ready", "protocol": ipc::PROTOCOL_VERSION});
    if ipc::write_message(&mut output, &ready, &[]).is_err() {
        return ExitCode::FAILURE;
    }

    loop {
        // Seul le message "load" porte des données : le HTML.
        let message = match ipc::read_message(&mut input, ipc::MAX_BINARY_FROM_CORE, |kind| kind == "load") {
            Ok(Some(message)) => message,
            Ok(None) => return ExitCode::SUCCESS, // le core a fermé le tube
            Err(_) => return ExitCode::from(EXIT_PROTOCOL_ERROR),
        };
        match engine.handle(&message, &mut output) {
            Ok(Next::Continue) => {}
            Ok(Next::Stop) => return ExitCode::SUCCESS,
            Err(_) => return ExitCode::from(EXIT_PROTOCOL_ERROR),
        }
    }
}

fn main() -> ExitCode {
    let worker = std::thread::Builder::new().stack_size(WORKER_STACK_SIZE).spawn(run);
    match worker.map(|handle| handle.join()) {
        Ok(Ok(code)) => code,
        _ => ExitCode::FAILURE,
    }
}
