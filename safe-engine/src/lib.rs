//! Moteur de rendu « mode sûr » de gotthard.
//!
//! Règles (CLAUDE.md) : n'exécute jamais de JavaScript, aucun accès réseau ni
//! fichier (garanti par la sandbox du core), ne parle au core que par l'IPC
//! (voir shared/safe_engine_ipc.md), et n'envoie jamais de commande au core :
//! seulement des événements et des données.
//!
//! Chaîne de rendu : html (analyse) -> style (CSS) -> layout (mise en page)
//! -> render (image), avec les polices de fonts.

pub mod css;
pub mod fonts;
pub mod html;
pub mod ipc;
pub mod layout;
pub mod page;
pub mod render;
pub mod style;
