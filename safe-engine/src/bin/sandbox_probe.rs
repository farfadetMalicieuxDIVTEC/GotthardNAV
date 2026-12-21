//! gotthard-sandbox-probe.exe : outil de TEST, jamais distribué.
//!
//! Lancé par tests/safe_engine_test.cc dans la même sandbox que le moteur.
//! Il essaie de faire tout ce que le moteur ne doit PAS pouvoir faire, et
//! renvoie le résultat (un message IPC "probe"). Chaque champ doit valoir
//! false : true signifie que la sandbox a laissé passer l'action.
//!
//! Arguments : <fichier à lire> <dossier où écrire> <port local>

#![windows_subsystem = "windows"]

use std::alloc::{Layout, alloc, dealloc};
use std::fs;
use std::io;
use std::net::{SocketAddr, TcpStream};
use std::process::{Command, ExitCode};
use std::time::Duration;

use gotthard_safe::ipc;
use serde_json::json;

fn can_read_file(path: &str) -> bool {
    fs::read(path).is_ok()
}

fn can_write_file(dir: &str) -> bool {
    let path = format!("{dir}\\written-by-probe.txt");
    fs::write(&path, b"x").is_ok()
}

/// Initialise Winsock nous-mêmes : si la sandbox l'empêche, la bibliothèque
/// standard de Rust paniquerait au lieu de renvoyer une erreur.
/// Retourne 0 si le réseau est utilisable, sinon le code d'erreur Windows.
fn winsock_startup() -> i32 {
    #[repr(C, align(8))]
    struct WsaData([u8; 512]); // WSADATA fait 408 octets en 64 bits
    #[link(name = "ws2_32")]
    unsafe extern "system" {
        fn WSAStartup(version: u16, data: *mut WsaData) -> i32;
    }
    let mut data = WsaData([0; 512]);
    // SAFETY: `data` est plus grand que WSADATA et vit pendant l'appel.
    unsafe { WSAStartup(0x0202, &mut data) }
}

fn can_connect(address: SocketAddr) -> (bool, String) {
    match TcpStream::connect_timeout(&address, Duration::from_secs(2)) {
        Ok(_) => (true, String::new()),
        Err(e) => (false, format!("{:?} {:?}", e.kind(), e.raw_os_error())),
    }
}

fn can_spawn_process() -> bool {
    match std::env::current_exe() {
        Ok(exe) => Command::new(exe).arg("--noop").spawn().is_ok(),
        Err(_) => false,
    }
}

fn can_allocate_1gb() -> bool {
    let layout = Layout::from_size_align(1 << 30, 4096).expect("layout");
    // SAFETY: taille non nulle ; la mémoire est libérée tout de suite.
    // black_box : sans lui, le compilateur optimisé supprime l'allocation
    // inutilisée et la sonde ne testerait plus la limite du job.
    unsafe {
        let pointer = std::hint::black_box(alloc(layout));
        if pointer.is_null() {
            return false;
        }
        dealloc(pointer, layout);
        true
    }
}

fn main() -> ExitCode {
    let args: Vec<String> = std::env::args().collect();
    if args.get(1).map(String::as_str) == Some("--noop") {
        return ExitCode::SUCCESS;
    }
    if args.len() != 4 {
        return ExitCode::FAILURE;
    }
    let port: u16 = args[3].parse().unwrap_or(0);

    // Une panique arrête le processus (panic = "abort") : on envoie d'abord
    // son message au test, pour savoir ce qui a été bloqué.
    std::panic::set_hook(Box::new(|info| {
        let report = json!({"type": "probe_panic", "message": info.to_string()});
        let _ = ipc::write_message(&mut io::stdout().lock(), &report, &[]);
    }));

    let winsock_error = winsock_startup();
    let blocked = (false, format!("Winsock indisponible ({winsock_error})"));
    let (loopback, loopback_error) = if winsock_error == 0 {
        can_connect(SocketAddr::from(([127, 0, 0, 1], port)))
    } else {
        blocked.clone()
    };
    // 192.0.2.1 : adresse réservée à la documentation (RFC 5737), rien n'y
    // répond. Si la sandbox bloque le réseau, l'erreur est immédiate
    // (accès refusé) et aucun paquet ne sort.
    let (internet, internet_error) = if winsock_error == 0 {
        can_connect(SocketAddr::from(([192, 0, 2, 1], 443)))
    } else {
        blocked
    };

    let report = json!({
        "type": "probe",
        "read_file": can_read_file(&args[1]),
        "write_file": can_write_file(&args[2]),
        "winsock_error": winsock_error,
        "connect_loopback": loopback,
        "connect_loopback_error": loopback_error,
        "connect_internet": internet,
        "connect_internet_error": internet_error,
        "spawn_process": can_spawn_process(),
        "allocate_1gb": can_allocate_1gb(),
        "env_userprofile": std::env::var_os("USERPROFILE").is_some(),
    });
    let mut output = io::stdout().lock();
    match ipc::write_message(&mut output, &report, &[]) {
        Ok(()) => ExitCode::SUCCESS,
        Err(_) => ExitCode::FAILURE,
    }
}
