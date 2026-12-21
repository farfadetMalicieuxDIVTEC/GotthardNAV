#pragma once

#include <windows.h>

#include <optional>
#include <string>

// Lancement d'un processus dans une sandbox Windows.
// Voir docs/0003-safe-engine-sandbox.md. Code Win32 pur (sans CEF), testé par
// tests/safe_engine_test.cc.

namespace gotthard {

// Poignée Windows fermée automatiquement.
class UniqueHandle {
 public:
  UniqueHandle() = default;
  explicit UniqueHandle(HANDLE handle) : handle_(handle) {}
  ~UniqueHandle() { Reset(); }
  UniqueHandle(UniqueHandle&& other) noexcept : handle_(other.Release()) {}
  UniqueHandle& operator=(UniqueHandle&& other) noexcept {
    if (this != &other) {
      Reset(other.Release());
    }
    return *this;
  }
  UniqueHandle(const UniqueHandle&) = delete;
  UniqueHandle& operator=(const UniqueHandle&) = delete;

  HANDLE Get() const { return handle_; }
  bool IsValid() const {
    return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE;
  }
  HANDLE Release() {
    HANDLE handle = handle_;
    handle_ = nullptr;
    return handle;
  }
  void Reset(HANDLE handle = nullptr) {
    if (IsValid()) {
      CloseHandle(handle_);
    }
    handle_ = handle;
  }

 private:
  HANDLE handle_ = nullptr;
};

struct SandboxedProcess {
  UniqueHandle process;
  // Fermer le job tue le processus (JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE).
  UniqueHandle job;
  UniqueHandle to_child;    // écrire ici = entrée standard du processus
  UniqueHandle from_child;  // lire ici = sortie standard du processus
};

// SECURITY: lance `exe_path` (avec `arguments`) dans une sandbox :
//   - AppContainer « LPAC » sans aucune capacité : pas de réseau, pas d'accès
//     aux fichiers de l'utilisateur ni au registre ;
//   - job object : aucun sous-processus, mémoire limitée, pas d'accès au
//     presse-papiers ni au bureau, tué si gotthard se ferme ;
//   - mitigations : pas d'appels système graphiques (win32k), pas de code
//     généré à l'exécution, DLL signées Microsoft uniquement ;
//   - environnement vide, seuls les deux tubes sont transmis.
// Retourne std::nullopt (et `error`) si l'une de ces protections ne peut pas
// être mise en place : on ne lance JAMAIS le processus sans sandbox.
std::optional<SandboxedProcess> LaunchSandboxedProcess(
    const std::wstring& exe_path,
    const std::wstring& arguments,
    std::wstring* error);

}  // namespace gotthard
