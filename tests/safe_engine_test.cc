// Tests du safe-engine dans sa sandbox (étape 5a).
//
// 1. Le moteur démarre dans la sandbox, répond, et s'arrête proprement.
// 2. Il s'arrête (code 2) sur tout message invalide.
// 3. La « sonde » (gotthard-sandbox-probe.exe, même sandbox) ne peut ni lire
//    ni écrire de fichier, ni se connecter au réseau, ni lancer de processus.
//
// Lancer : ctest --test-dir build   (ou build\Debug\gotthard_safe_engine_test.exe)

#include <winsock2.h>
#include <ws2tcpip.h>

#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "core/safe_engine_ipc.h"
#include "core/sandbox_launcher.h"

namespace {

using gotthard::LaunchSandboxedProcess;
using gotthard::SandboxedProcess;
namespace safe_ipc = gotthard::safe_ipc;

int g_failures = 0;
int g_checks = 0;

void Check(bool condition, const char* what) {
  ++g_checks;
  if (!condition) {
    ++g_failures;
    std::printf("ÉCHEC : %s\n", what);
  }
}

std::wstring ExeDirectory() {
  wchar_t path[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, path, MAX_PATH);
  std::wstring result(path);
  return result.substr(0, result.find_last_of(L'\\'));
}

std::string Narrow(const std::wstring& text) {
  const int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, nullptr,
                                       0, nullptr, nullptr);
  std::string out(size > 0 ? size - 1 : 0, '\0');
  if (size > 1) {
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), -1, out.data(), size,
                        nullptr, nullptr);
  }
  return out;
}

std::optional<SandboxedProcess> Launch(const wchar_t* exe_name,
                                       const std::wstring& arguments = {}) {
  std::wstring error;
  auto process =
      LaunchSandboxedProcess(ExeDirectory() + L"\\" + exe_name, arguments, &error);
  if (!process) {
    std::printf("Lancement impossible : %s\n", Narrow(error).c_str());
  }
  return process;
}

// Lit exactement `size` octets, avec un délai maximal.
bool ReadExact(HANDLE pipe, void* buffer, DWORD size, DWORD timeout_ms) {
  auto* out = static_cast<char*>(buffer);
  DWORD total = 0;
  const ULONGLONG deadline = GetTickCount64() + timeout_ms;
  while (total < size) {
    DWORD available = 0;
    if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) {
      return false;  // tube fermé : le processus est terminé
    }
    if (available == 0) {
      if (GetTickCount64() > deadline) {
        return false;
      }
      Sleep(10);
      continue;
    }
    DWORD read = 0;
    const DWORD wanted = (size - total < available) ? size - total : available;
    if (!ReadFile(pipe, out + total, wanted, &read, nullptr)) {
      return false;
    }
    total += read;
  }
  return true;
}

// Lit un message du moteur ; retourne sa partie JSON (et la taille de ses
// données binaires dans `binary_size`).
std::optional<std::string> ReadMessage(HANDLE pipe, DWORD timeout_ms = 5000,
                                       size_t* binary_size = nullptr) {
  uint8_t header_bytes[safe_ipc::kHeaderSize];
  if (!ReadExact(pipe, header_bytes, sizeof(header_bytes), timeout_ms)) {
    return std::nullopt;
  }
  auto header = safe_ipc::ParseHeader(header_bytes, safe_ipc::kMaxBinaryFromEngine);
  if (!header) {
    return std::nullopt;
  }
  std::string json(header->json_size, '\0');
  std::vector<char> binary(header->binary_size);
  if (!ReadExact(pipe, json.data(), header->json_size, timeout_ms) ||
      !ReadExact(pipe, binary.data(), header->binary_size, timeout_ms)) {
    return std::nullopt;
  }
  if (binary_size) {
    *binary_size = binary.size();
  }
  return json;
}

bool WriteAll(HANDLE pipe, const std::string& bytes) {
  DWORD written = 0;
  return WriteFile(pipe, bytes.data(), static_cast<DWORD>(bytes.size()),
                   &written, nullptr) &&
         written == bytes.size();
}

bool Send(HANDLE pipe, const std::string& json) {
  return WriteAll(pipe, safe_ipc::EncodeMessage(json, {}, safe_ipc::kMaxBinaryToEngine));
}

std::optional<DWORD> WaitExit(const SandboxedProcess& process, DWORD timeout_ms = 5000) {
  if (WaitForSingleObject(process.process.Get(), timeout_ms) != WAIT_OBJECT_0) {
    return std::nullopt;
  }
  DWORD code = 0;
  GetExitCodeProcess(process.process.Get(), &code);
  return code;
}

bool Contains(const std::optional<std::string>& text, const char* part) {
  return text && text->find(part) != std::string::npos;
}

void TestIpcFormat() {
  const std::string message = safe_ipc::EncodeMessage(R"({"type":"ping"})", {}, 0);
  Check(message.size() == 8 + 15, "en-tête + JSON");
  uint8_t header[8];
  std::memcpy(header, message.data(), 8);
  auto parsed = safe_ipc::ParseHeader(header, 0);
  Check(parsed && parsed->json_size == 15 && parsed->binary_size == 0, "en-tête relu");

  const uint8_t huge[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0};
  Check(!safe_ipc::ParseHeader(huge, 0), "JSON trop grand refusé");
  const uint8_t too_much_binary[8] = {16, 0, 0, 0, 1, 0, 0, 0};
  Check(!safe_ipc::ParseHeader(too_much_binary, 0), "données binaires refusées");
  Check(safe_ipc::EncodeMessage("x", {}, 0).empty(), "JSON trop court refusé");
}

void TestEngineHandshake() {
  auto engine = Launch(L"gotthard-safe.exe");
  Check(engine.has_value(), "moteur lancé dans la sandbox");
  if (!engine) {
    return;
  }
  auto ready = ReadMessage(engine->from_child.Get());
  Check(Contains(ready, R"("type":"ready")") && Contains(ready, R"("protocol":1)"),
        "message ready reçu");

  Check(Send(engine->to_child.Get(), R"({"type":"ping","id":7})"), "ping envoyé");
  auto pong = ReadMessage(engine->from_child.Get());
  Check(Contains(pong, R"("type":"pong")") && Contains(pong, R"("id":7)"), "pong reçu");

  Check(Send(engine->to_child.Get(), R"({"type":"shutdown"})"), "shutdown envoyé");
  Check(WaitExit(*engine) == 0u, "arrêt propre (code 0)");
}

// Le moteur doit s'arrêter avec le code 2 après ce message.
void ExpectProtocolError(const std::string& bytes, const char* what) {
  auto engine = Launch(L"gotthard-safe.exe");
  if (!engine) {
    Check(false, what);
    return;
  }
  ReadMessage(engine->from_child.Get());  // ready
  WriteAll(engine->to_child.Get(), bytes);
  Check(WaitExit(*engine) == 2u, what);
}

void TestEngineRejectsInvalidMessages() {
  ExpectProtocolError(std::string("\xFF\xFF\xFF\xFF\0\0\0\0", 8),
                      "taille JSON énorme -> arrêt");
  ExpectProtocolError(safe_ipc::EncodeMessage(R"({"type":"exec"})", {}, 1),
                      "type inconnu -> arrêt");
  ExpectProtocolError(safe_ipc::EncodeMessage(R"({"type":"ping","id":1,"x":2})", {}, 1),
                      "champ en trop -> arrêt");
  ExpectProtocolError(safe_ipc::EncodeMessage(R"({"type":"ping","id":"1"})", {}, 1),
                      "champ de mauvais type -> arrêt");
  const uint8_t payload[3] = {1, 2, 3};
  ExpectProtocolError(safe_ipc::EncodeMessage(R"({"type":"ping","id":1})", payload, 16),
                      "données binaires sur ping -> arrêt");
  ExpectProtocolError("[1,2]garbage", "octets aléatoires -> arrêt");
  ExpectProtocolError(
      safe_ipc::EncodeMessage(R"({"type":"render","width":10,"height":10,"scroll_y":0,"scale":100})", {}, 1),
      "render avant load -> arrêt");
  ExpectProtocolError(
      safe_ipc::EncodeMessage(R"({"type":"click","x":1,"y":1})", {}, 1),
      "click avant load -> arrêt");
  const uint8_t page[4] = {'<', 'p', '>', 'x'};
  ExpectProtocolError(safe_ipc::EncodeMessage(R"({"type":"load"})", page, 16),
                      "load sans snapshot -> arrêt");
  ExpectProtocolError(safe_ipc::EncodeMessage(R"({"type":"load","snapshot":1})", page, 16),
                      "load avec snapshot non booléen -> arrêt");
  {
    // HTML annoncé plus grand que 5 Mio : refusé avant toute allocation.
    std::string header = safe_ipc::EncodeMessage(R"({"type":"load","snapshot":false})", {}, 1);
    const uint32_t too_big = safe_ipc::kMaxBinaryToEngine + 1;
    std::memcpy(header.data() + 4, &too_big, 4);
    ExpectProtocolError(header, "HTML trop grand -> arrêt");
  }

  // Tube fermé par le core : arrêt propre.
  auto engine = Launch(L"gotthard-safe.exe");
  if (engine) {
    ReadMessage(engine->from_child.Get());
    engine->to_child.Reset();
    Check(WaitExit(*engine) == 0u, "tube fermé -> arrêt propre");
  }
}

bool SendWithBinary(HANDLE pipe, const std::string& json, const std::string& data) {
  return WriteAll(pipe, safe_ipc::EncodeMessage(
                            json,
                            std::span<const uint8_t>(
                                reinterpret_cast<const uint8_t*>(data.data()), data.size()),
                            safe_ipc::kMaxBinaryToEngine));
}

void TestEngineRendering() {
  auto engine = Launch(L"gotthard-safe.exe");
  Check(engine.has_value(), "moteur lancé (rendu)");
  if (!engine) {
    return;
  }
  HANDLE in = engine->to_child.Get();
  HANDLE out = engine->from_child.Get();
  ReadMessage(out);  // ready

  const std::string html =
      "<html><head><title>Titre \"test\"</title></head>"
      "<body style='margin:0'><p style='margin:0'><a href='/suite'>LIEN</a></p>"
      "<script>while(true){}</script></body></html>";
  Check(SendWithBinary(in, R"({"type":"load","snapshot":false})", html), "load envoyé");
  auto loaded = ReadMessage(out);
  Check(Contains(loaded, R"("type":"loaded")") && Contains(loaded, R"(Titre \"test\")"),
        "page chargée, titre reçu");

  Check(Send(in, R"({"type":"render","width":400,"height":300,"scroll_y":0,"scale":100})"),
        "render envoyé");
  size_t pixels = 0;
  auto frame = ReadMessage(out, 10000, &pixels);
  Check(Contains(frame, R"("type":"frame")") && Contains(frame, R"("width":400)") &&
            Contains(frame, R"("height":300)"),
        "image reçue");
  Check(pixels == 400u * 300u * 4u, "image de la bonne taille");

  Check(Send(in, R"({"type":"click","x":5,"y":10})"), "clic envoyé");
  auto navigate = ReadMessage(out);
  Check(Contains(navigate, R"({"href":"/suite","type":"navigate_request"})"),
        "clic sur le lien -> navigate_request");

  // Clic hors lien : aucune réponse ; le moteur répond toujours au ping.
  Send(in, R"({"type":"click","x":390,"y":290})");
  Send(in, R"({"type":"ping","id":3})");
  Check(Contains(ReadMessage(out), R"("type":"pong")"), "clic hors lien sans réponse");

  Send(in, R"({"type":"shutdown"})");
  Check(WaitExit(*engine) == 0u, "arrêt propre après rendu");
}

void TestSandboxProbe() {
  // Un fichier lisible par l'utilisateur, dans un dossier où il peut écrire.
  wchar_t temp[MAX_PATH] = {};
  GetTempPathW(MAX_PATH, temp);
  const std::wstring dir = std::wstring(temp) + L"gotthard-sandbox-test-" +
                           std::to_wstring(GetCurrentProcessId());
  CreateDirectoryW(dir.c_str(), nullptr);
  const std::wstring secret = dir + L"\\secret.txt";
  HANDLE file = CreateFileW(secret.c_str(), GENERIC_WRITE, 0, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  DWORD written = 0;
  WriteFile(file, "secret", 6, &written, nullptr);
  CloseHandle(file);

  // Un serveur local (127.0.0.1) auquel la sonde essaie de se connecter.
  WSADATA wsa;
  WSAStartup(MAKEWORD(2, 2), &wsa);
  SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
  sockaddr_in address = {};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address));
  listen(listener, 1);
  int length = sizeof(address);
  getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length);
  const int port = ntohs(address.sin_port);

  auto probe = Launch(L"gotthard-sandbox-probe.exe",
                      L"\"" + secret + L"\" \"" + dir + L"\" " + std::to_wstring(port));
  Check(probe.has_value(), "sonde lancée dans la sandbox");
  if (probe) {
    auto report = ReadMessage(probe->from_child.Get(), 20000);
    std::printf("Rapport de la sonde : %s\n", report ? report->c_str() : "(aucun)");
    if (!report) {
      const auto code = WaitExit(*probe);
      std::printf("Code de sortie de la sonde : 0x%08lX\n",
                  static_cast<unsigned long>(code.value_or(0xFFFFFFFF)));
    }
    Check(Contains(report, R"("type":"probe")"), "rapport reçu");
    Check(Contains(report, R"("read_file":false)"), "lecture de fichier bloquée");
    Check(Contains(report, R"("write_file":false)"), "écriture de fichier bloquée");
    Check(Contains(report, R"("connect_loopback":false)"), "connexion locale bloquée");
    Check(Contains(report, R"("connect_internet":false)"), "connexion internet bloquée");
    Check(Contains(report, R"("spawn_process":false)"), "sous-processus bloqué");
    Check(Contains(report, R"("allocate_1gb":false)"), "mémoire limitée");
    Check(Contains(report, R"("env_userprofile":false)"), "environnement vide");
    Check(WaitExit(*probe) == 0u, "sonde terminée");
  }

  closesocket(listener);
  WSACleanup();
  DeleteFileW((dir + L"\\written-by-probe.txt").c_str());
  DeleteFileW(secret.c_str());
  RemoveDirectoryW(dir.c_str());
}

}  // namespace

int main() {
  TestIpcFormat();
  TestEngineHandshake();
  TestEngineRejectsInvalidMessages();
  TestEngineRendering();
  TestSandboxProbe();
  std::printf("%d vérifications, %d échec(s)\n", g_checks, g_failures);
  return g_failures == 0 ? 0 : 1;
}
