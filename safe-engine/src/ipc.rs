//! Format des messages entre le core et le moteur.
//! Description complète : shared/safe_engine_ipc.md.
//!
//! Un message = en-tête de 8 octets (taille du JSON, taille des données
//! binaires, en u32 little-endian), puis le JSON (un objet avec un champ
//! "type"), puis les données binaires éventuelles.
//!
//! SECURITY: toutes les tailles sont vérifiées AVANT d'allouer la mémoire.
//! Un message invalide est une erreur : le moteur s'arrête (il ne tente
//! jamais de « deviner » la suite).

use std::io::{self, Read, Write};

use serde_json::{Map, Value};

/// Version du protocole, envoyée dans le message `ready`.
pub const PROTOCOL_VERSION: u64 = 1;

pub const HEADER_SIZE: usize = 8;
/// Taille maximale de la partie JSON d'un message (dans les deux sens).
pub const MAX_JSON_SIZE: u32 = 64 * 1024;
/// Données binaires maximales reçues du core (le HTML d'une page).
pub const MAX_BINARY_FROM_CORE: u32 = 5 * 1024 * 1024;
/// Données binaires maximales envoyées au core (une image 4096 x 4096 BGRA).
pub const MAX_BINARY_TO_CORE: u32 = 4096 * 4096 * 4;

#[derive(Debug)]
pub struct Message {
    pub kind: String,
    pub fields: Map<String, Value>,
    pub binary: Vec<u8>,
}

#[derive(Debug)]
pub enum IpcError {
    Io(io::Error),
    /// Le tube s'est fermé au milieu d'un message.
    Truncated,
    TooLarge,
    InvalidJson,
    MissingType,
    /// Données binaires sur un type de message qui n'en accepte pas.
    UnexpectedBinary,
    /// Champs absents, en trop, ou de mauvais type.
    InvalidFields,
}

impl From<io::Error> for IpcError {
    fn from(error: io::Error) -> Self {
        IpcError::Io(error)
    }
}

/// Lit exactement `buffer.len()` octets. Retourne le nombre lu : moins que
/// demandé seulement si le tube est fermé.
fn read_full(reader: &mut impl Read, buffer: &mut [u8]) -> io::Result<usize> {
    let mut total = 0;
    while total < buffer.len() {
        match reader.read(&mut buffer[total..]) {
            Ok(0) => break,
            Ok(n) => total += n,
            Err(e) if e.kind() == io::ErrorKind::Interrupted => continue,
            Err(e) => return Err(e),
        }
    }
    Ok(total)
}

/// Lit un message.
///
/// - `Ok(None)` : le tube est fermé proprement (entre deux messages).
/// - `max_binary` : limite des données binaires pour ce sens de communication.
/// - `binary_allowed` : dit quels types de message peuvent porter des données.
pub fn read_message(
    reader: &mut impl Read,
    max_binary: u32,
    binary_allowed: impl Fn(&str) -> bool,
) -> Result<Option<Message>, IpcError> {
    let mut header = [0u8; HEADER_SIZE];
    let got = read_full(reader, &mut header)?;
    if got == 0 {
        return Ok(None);
    }
    if got < HEADER_SIZE {
        return Err(IpcError::Truncated);
    }
    let json_size = u32::from_le_bytes([header[0], header[1], header[2], header[3]]);
    let binary_size = u32::from_le_bytes([header[4], header[5], header[6], header[7]]);
    // Le plus petit JSON valide avec un type fait plus de 2 octets ("{}").
    if json_size < 2 || json_size > MAX_JSON_SIZE || binary_size > max_binary {
        return Err(IpcError::TooLarge);
    }

    let mut json = vec![0u8; json_size as usize];
    if read_full(reader, &mut json)? < json.len() {
        return Err(IpcError::Truncated);
    }
    let fields = match serde_json::from_slice::<Value>(&json) {
        Ok(Value::Object(map)) => map,
        _ => return Err(IpcError::InvalidJson),
    };
    let kind = match fields.get("type") {
        Some(Value::String(kind)) => kind.clone(),
        _ => return Err(IpcError::MissingType),
    };
    if binary_size > 0 && !binary_allowed(&kind) {
        return Err(IpcError::UnexpectedBinary);
    }

    let mut binary = vec![0u8; binary_size as usize];
    if read_full(reader, &mut binary)? < binary.len() {
        return Err(IpcError::Truncated);
    }
    Ok(Some(Message { kind, fields, binary }))
}

/// Écrit un message complet, puis vide le tampon.
pub fn write_message(writer: &mut impl Write, json: &Value, binary: &[u8]) -> io::Result<()> {
    let text = serde_json::to_vec(json).map_err(io::Error::other)?;
    let json_size = u32::try_from(text.len())
        .ok()
        .filter(|size| *size <= MAX_JSON_SIZE)
        .ok_or_else(|| io::Error::other("JSON trop grand"))?;
    let binary_size = u32::try_from(binary.len())
        .ok()
        .filter(|size| *size <= MAX_BINARY_TO_CORE)
        .ok_or_else(|| io::Error::other("données trop grandes"))?;

    let mut header = [0u8; HEADER_SIZE];
    header[..4].copy_from_slice(&json_size.to_le_bytes());
    header[4..].copy_from_slice(&binary_size.to_le_bytes());
    writer.write_all(&header)?;
    writer.write_all(&text)?;
    writer.write_all(binary)?;
    writer.flush()
}

impl Message {
    /// SECURITY: le message contient exactement ces champs (en plus de "type").
    pub fn expect_fields(&self, names: &[&str]) -> Result<(), IpcError> {
        let expected = names.len() + 1;
        if self.fields.len() != expected || !names.iter().all(|n| self.fields.contains_key(*n)) {
            return Err(IpcError::InvalidFields);
        }
        Ok(())
    }

    /// Booléen, sinon erreur.
    pub fn get_bool(&self, name: &str) -> Result<bool, IpcError> {
        self.fields
            .get(name)
            .and_then(Value::as_bool)
            .ok_or(IpcError::InvalidFields)
    }

    /// Entier positif ou nul (u64), sinon erreur.
    pub fn get_u64(&self, name: &str) -> Result<u64, IpcError> {
        self.fields
            .get(name)
            .and_then(Value::as_u64)
            .ok_or(IpcError::InvalidFields)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    fn encode(json_text: &[u8], binary: &[u8]) -> Vec<u8> {
        let mut out = Vec::new();
        out.extend_from_slice(&(json_text.len() as u32).to_le_bytes());
        out.extend_from_slice(&(binary.len() as u32).to_le_bytes());
        out.extend_from_slice(json_text);
        out.extend_from_slice(binary);
        out
    }

    fn read(bytes: &[u8]) -> Result<Option<Message>, IpcError> {
        read_message(&mut &bytes[..], MAX_BINARY_FROM_CORE, |kind| kind == "load")
    }

    #[test]
    fn round_trip() {
        let mut buffer = Vec::new();
        write_message(&mut buffer, &json!({"type": "load", "url": "https://a.ch/"}), b"<p>x</p>")
            .unwrap();
        let message = read(&buffer).unwrap().unwrap();
        assert_eq!(message.kind, "load");
        assert_eq!(message.binary, b"<p>x</p>");
        assert!(message.expect_fields(&["url"]).is_ok());
        assert!(message.expect_fields(&[]).is_err());
    }

    #[test]
    fn empty_stream_is_clean_end() {
        assert!(read(&[]).unwrap().is_none());
    }

    #[test]
    fn rejects_truncated_messages() {
        let full = encode(br#"{"type":"ping","id":1}"#, &[]);
        for cut in 1..full.len() {
            assert!(matches!(read(&full[..cut]), Err(IpcError::Truncated)), "coupé à {cut}");
        }
    }

    #[test]
    fn rejects_sizes_before_allocating() {
        let mut huge = Vec::new();
        huge.extend_from_slice(&u32::MAX.to_le_bytes());
        huge.extend_from_slice(&0u32.to_le_bytes());
        assert!(matches!(read(&huge), Err(IpcError::TooLarge)));

        let mut huge_binary = Vec::new();
        huge_binary.extend_from_slice(&16u32.to_le_bytes());
        huge_binary.extend_from_slice(&(MAX_BINARY_FROM_CORE + 1).to_le_bytes());
        assert!(matches!(read(&huge_binary), Err(IpcError::TooLarge)));

        assert!(matches!(read(&encode(b"{", &[])), Err(IpcError::TooLarge)));
    }

    #[test]
    fn rejects_bad_json() {
        assert!(matches!(read(&encode(b"[1,2]", &[])), Err(IpcError::InvalidJson)));
        assert!(matches!(read(&encode(b"{not json}", &[])), Err(IpcError::InvalidJson)));
        assert!(matches!(read(&encode(br#"{"id":1}"#, &[])), Err(IpcError::MissingType)));
        assert!(matches!(read(&encode(br#"{"type":3}"#, &[])), Err(IpcError::MissingType)));
    }

    #[test]
    fn rejects_binary_on_wrong_type() {
        let bytes = encode(br#"{"type":"ping","id":1}"#, b"abc");
        assert!(matches!(read(&bytes), Err(IpcError::UnexpectedBinary)));
    }

    #[test]
    fn random_bytes_never_panic() {
        // Générateur pseudo-aléatoire simple (pas de dépendance).
        let mut state: u64 = 0x9E37_79B9_7F4A_7C15;
        for _ in 0..20_000 {
            let mut bytes = Vec::new();
            state ^= state << 13;
            state ^= state >> 7;
            state ^= state << 17;
            let len = (state % 64) as usize;
            for _ in 0..len {
                state ^= state << 13;
                state ^= state >> 7;
                state ^= state << 17;
                bytes.push(state as u8);
            }
            let _ = read(&bytes);
        }
    }

    #[test]
    fn get_u64_checks_type() {
        let message = read(&encode(br#"{"type":"ping","id":"7"}"#, &[])).unwrap().unwrap();
        assert!(message.get_u64("id").is_err());
        let message = read(&encode(br#"{"type":"ping","id":-1}"#, &[])).unwrap().unwrap();
        assert!(message.get_u64("id").is_err());
    }
}
