#include "core/safe_engine_host.h"

#include <algorithm>
#include <cstdint>
#include <span>

#include "include/base/cef_callback.h"
#include "include/cef_parser.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/wrapper/cef_helpers.h"

#include "core/safe_engine_ipc.h"

namespace gotthard {

namespace {

constexpr wchar_t kEngineExe[] = L"gotthard-safe.exe";

// gotthard-safe.exe est à côté de gotthard.exe.
std::wstring EnginePath() {
  wchar_t path[MAX_PATH] = {};
  const DWORD length = GetModuleFileNameW(nullptr, path, MAX_PATH);
  if (length == 0 || length >= MAX_PATH) {
    return std::wstring();
  }
  std::wstring result(path, length);
  return result.substr(0, result.find_last_of(L'\\') + 1) + kEngineExe;
}

std::string Narrow(const std::wstring& text) {
  std::string out;
  for (wchar_t c : text) {
    out.push_back(c < 128 ? static_cast<char>(c) : '?');
  }
  return out;
}

// Lit exactement `size` octets (bloquant). false si le tube est fermé.
bool ReadAll(HANDLE pipe, char* buffer, size_t size) {
  size_t total = 0;
  while (total < size) {
    DWORD chunk = 0;
    const DWORD wanted = static_cast<DWORD>(std::min<size_t>(size - total, 1 << 20));
    if (!ReadFile(pipe, buffer + total, wanted, &chunk, nullptr) || chunk == 0) {
      return false;
    }
    total += chunk;
  }
  return true;
}

bool WriteAll(HANDLE pipe, const std::string& bytes) {
  size_t total = 0;
  while (total < bytes.size()) {
    DWORD written = 0;
    const DWORD wanted = static_cast<DWORD>(std::min<size_t>(bytes.size() - total, 1 << 20));
    if (!WriteFile(pipe, bytes.data() + total, wanted, &written, nullptr) || written == 0) {
      return false;
    }
    total += written;
  }
  return true;
}

}  // namespace

SafeEngineHost::SafeEngineHost(SafeEngineHostDelegate* delegate)
    : delegate_(delegate) {}

SafeEngineHost::~SafeEngineHost() {
  Stop();
}

bool SafeEngineHost::Start(std::string* error) {
  CEF_REQUIRE_UI_THREAD();
  const std::wstring path = EnginePath();
  std::wstring launch_error;
  // SECURITY: lancement uniquement dans la sandbox (voir sandbox_launcher.h).
  process_ = LaunchSandboxedProcess(path, std::wstring(), &launch_error);
  if (!process_) {
    *error = Narrow(launch_error);
    return false;
  }
  // Les fils ne font que lire/écrire les tubes ; ils ne touchent jamais au
  // délégué (tout passe par le thread UI).
  reader_ = std::thread(&SafeEngineHost::ReaderLoop, this, process_->from_child.Get());
  writer_ = std::thread(&SafeEngineHost::WriterLoop, this, process_->to_child.Get());
  return true;
}

void SafeEngineHost::Send(const std::string& json, const std::string& binary) {
  CEF_REQUIRE_UI_THREAD();
  std::string bytes = safe_ipc::EncodeMessage(
      json,
      std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(binary.data()), binary.size()),
      safe_ipc::kMaxBinaryToEngine);
  if (bytes.empty()) {
    return;  // Trop grand : jamais envoyé (vérifié avant par l'appelant).
  }
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) {
      return;
    }
    outgoing_.push_back(std::move(bytes));
  }
  wake_writer_.notify_one();
}

void SafeEngineHost::Stop() {
  delegate_ = nullptr;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_ && !reader_.joinable() && !writer_.joinable()) {
      return;
    }
    stopping_ = true;
    outgoing_.clear();
  }
  wake_writer_.notify_all();
  if (process_) {
    // Fermer le job tue le moteur (JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE) : ses
    // tubes se ferment, les fils bloqués sur ReadFile/WriteFile se terminent.
    process_->job.Reset();
    WaitForSingleObject(process_->process.Get(), 5000);
  }
  // Par sécurité : ne jamais attendre le fil sur lequel on s'exécute.
  for (std::thread* worker : {&reader_, &writer_}) {
    if (worker->joinable()) {
      if (worker->get_id() == std::this_thread::get_id()) {
        worker->detach();
      } else {
        worker->join();
      }
    }
  }
  process_.reset();
}

void SafeEngineHost::ReaderLoop(HANDLE from_child) {
  for (;;) {
    uint8_t header_bytes[safe_ipc::kHeaderSize];
    if (!ReadAll(from_child, reinterpret_cast<char*>(header_bytes), sizeof(header_bytes))) {
      CefPostTask(TID_UI, base::BindOnce(&SafeEngineHost::FailOnUi, CefRefPtr<SafeEngineHost>(this),
                                         std::string("le moteur s'est arrêté")));
      return;
    }
    // SECURITY: tailles vérifiées avant toute allocation.
    const auto header = safe_ipc::ParseHeader(header_bytes, safe_ipc::kMaxBinaryFromEngine);
    if (!header) {
      CefPostTask(TID_UI, base::BindOnce(&SafeEngineHost::FailOnUi, CefRefPtr<SafeEngineHost>(this),
                                         std::string("message trop grand")));
      return;
    }
    std::string json(header->json_size, '\0');
    std::string binary(header->binary_size, '\0');
    if (!ReadAll(from_child, json.data(), json.size()) ||
        !ReadAll(from_child, binary.data(), binary.size())) {
      CefPostTask(TID_UI, base::BindOnce(&SafeEngineHost::FailOnUi, CefRefPtr<SafeEngineHost>(this),
                                         std::string("message coupé")));
      return;
    }
    CefPostTask(TID_UI, base::BindOnce(&SafeEngineHost::DeliverOnUi, CefRefPtr<SafeEngineHost>(this),
                                       std::move(json), std::move(binary)));
  }
}

void SafeEngineHost::WriterLoop(HANDLE to_child) {
  for (;;) {
    std::string bytes;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_writer_.wait(lock, [this] { return stopping_ || !outgoing_.empty(); });
      if (stopping_) {
        return;
      }
      bytes = std::move(outgoing_.front());
      outgoing_.pop_front();
    }
    if (!WriteAll(to_child, bytes)) {
      return;  // Moteur arrêté : le fil de lecture le signale.
    }
  }
}

void SafeEngineHost::DeliverOnUi(std::string json, std::string binary) {
  CEF_REQUIRE_UI_THREAD();
  if (!delegate_) {
    return;
  }
  // SECURITY: le JSON vient d'un processus qui affiche des pages hostiles :
  // il est analysé ici, et chaque champ est vérifié par le délégué.
  CefRefPtr<CefValue> value = CefParseJSON(json, JSON_PARSER_RFC);
  if (!value || value->GetType() != VTYPE_DICTIONARY) {
    FailOnUi("message invalide");
    return;
  }
  CefRefPtr<CefDictionaryValue> message = value->GetDictionary();
  if (message->GetType("type") != VTYPE_STRING) {
    FailOnUi("message sans type");
    return;
  }
  const std::string type = message->GetString("type").ToString();
  delegate_->OnEngineMessage(type, message, std::move(binary));
}

void SafeEngineHost::FailOnUi(std::string reason) {
  CEF_REQUIRE_UI_THREAD();
  SafeEngineHostDelegate* delegate = delegate_;
  if (!delegate) {
    return;
  }
  Stop();
  delegate->OnEngineFailed(reason);
}

}  // namespace gotthard
