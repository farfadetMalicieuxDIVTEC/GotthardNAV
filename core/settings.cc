#include "core/settings.h"

#include <windows.h>

#include <dpapi.h>
#include <shlobj.h>

#include <optional>
#include <utility>
#include <vector>

#include "include/base/cef_logging.h"
#include "include/cef_parser.h"
#include "include/cef_values.h"
#include "include/wrapper/cef_helpers.h"

#include "core/paths.h"
#include "core/search_engines.h"

namespace gotthard {

namespace {

constexpr int kSettingsVersion = 1;

// Taille maximale du fichier lu (il fait normalement moins de 1 Ko).
constexpr DWORD kMaxFileSize = 1024 * 1024;

// SECURITY: « entropie » DPAPI propre à gotthard. Ce n'est pas un secret :
// elle évite seulement qu'un autre programme qui appelle CryptUnprotectData
// sans la connaître déchiffre le fichier par erreur.
constexpr char kEntropy[] = "gotthard-settings-v1";

Settings& MutableSettings() {
  static Settings settings{std::string(kDefaultSearchEngineId)};
  return settings;
}

std::wstring SettingsPath() {
  const std::wstring dir = GetProfileDirectory();
  return dir.empty() ? std::wstring() : dir + L"\\settings.dat";
}

DATA_BLOB EntropyBlob() {
  DATA_BLOB blob;
  blob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(kEntropy));
  blob.cbData = static_cast<DWORD>(sizeof(kEntropy) - 1);
  return blob;
}

// SECURITY: chiffrement par DPAPI (CryptProtectData), lié à la session
// Windows de l'utilisateur. Aucune crypto maison.
std::optional<std::vector<BYTE>> Encrypt(const std::string& plain) {
  DATA_BLOB in;
  in.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(plain.data()));
  in.cbData = static_cast<DWORD>(plain.size());
  DATA_BLOB entropy = EntropyBlob();
  DATA_BLOB out = {};
  if (!CryptProtectData(&in, L"gotthard", &entropy, nullptr, nullptr,
                        CRYPTPROTECT_UI_FORBIDDEN, &out)) {
    return std::nullopt;
  }
  std::vector<BYTE> result(out.pbData, out.pbData + out.cbData);
  LocalFree(out.pbData);
  return result;
}

// SECURITY: déchiffrement par DPAPI. Échoue si le fichier a été modifié,
// copié depuis un autre compte, ou chiffré sans notre entropie.
std::optional<std::string> Decrypt(const std::vector<BYTE>& data) {
  DATA_BLOB in;
  in.pbData = const_cast<BYTE*>(data.data());
  in.cbData = static_cast<DWORD>(data.size());
  DATA_BLOB entropy = EntropyBlob();
  DATA_BLOB out = {};
  if (!CryptUnprotectData(&in, nullptr, &entropy, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &out)) {
    return std::nullopt;
  }
  std::string result(reinterpret_cast<char*>(out.pbData), out.cbData);
  SecureZeroMemory(out.pbData, out.cbData);
  LocalFree(out.pbData);
  return result;
}

std::optional<std::vector<BYTE>> ReadFileBytes(const std::wstring& path) {
  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ,
                            nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                            nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return std::nullopt;
  }
  std::optional<std::vector<BYTE>> result;
  LARGE_INTEGER size = {};
  if (GetFileSizeEx(file, &size) && size.QuadPart > 0 &&
      size.QuadPart <= kMaxFileSize) {
    std::vector<BYTE> data(static_cast<size_t>(size.QuadPart));
    DWORD read = 0;
    if (ReadFile(file, data.data(), static_cast<DWORD>(data.size()), &read,
                 nullptr) &&
        read == data.size()) {
      result = std::move(data);
    }
  }
  CloseHandle(file);
  return result;
}

// Écriture atomique : fichier temporaire, puis remplacement. En cas de coupure
// de courant, on garde soit l'ancien fichier, soit le nouveau, jamais un
// fichier à moitié écrit.
bool WriteFileAtomically(const std::wstring& path,
                         const std::vector<BYTE>& data) {
  const std::wstring tmp_path = path + L".tmp";
  HANDLE file = CreateFileW(tmp_path.c_str(), GENERIC_WRITE, 0, nullptr,
                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    return false;
  }
  DWORD written = 0;
  const bool ok = WriteFile(file, data.data(), static_cast<DWORD>(data.size()),
                            &written, nullptr) &&
                  written == data.size() && FlushFileBuffers(file);
  CloseHandle(file);
  if (!ok ||
      !MoveFileExW(tmp_path.c_str(), path.c_str(),
                   MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
    DeleteFileW(tmp_path.c_str());
    return false;
  }
  return true;
}

std::string ToJson(const Settings& settings) {
  CefRefPtr<CefDictionaryValue> dict = CefDictionaryValue::Create();
  dict->SetInt("version", kSettingsVersion);
  dict->SetString("search_engine", settings.search_engine);
  CefRefPtr<CefValue> value = CefValue::Create();
  value->SetDictionary(dict);
  return CefWriteJSON(value, JSON_WRITER_DEFAULT).ToString();
}

// SECURITY: le contenu déchiffré est quand même validé (type et valeur de
// chaque champ) ; toute valeur inconnue est remplacée par le défaut.
Settings FromJson(const std::string& json) {
  Settings settings{std::string(kDefaultSearchEngineId)};
  CefRefPtr<CefValue> value =
      CefParseJSON(json.data(), json.size(), JSON_PARSER_RFC);
  if (!value || value->GetType() != VTYPE_DICTIONARY) {
    return settings;
  }
  CefRefPtr<CefDictionaryValue> dict = value->GetDictionary();
  if (dict->GetType("version") != VTYPE_INT ||
      dict->GetInt("version") != kSettingsVersion) {
    return settings;
  }
  if (dict->GetType("search_engine") == VTYPE_STRING) {
    const std::string id = dict->GetString("search_engine").ToString();
    if (FindSearchEngine(id)) {
      settings.search_engine = id;
    }
  }
  return settings;
}

bool SaveSettings(const Settings& settings) {
  const std::wstring path = SettingsPath();
  if (path.empty()) {
    return false;
  }
  // Normalement déjà créé par CEF (dossier du profil).
  SHCreateDirectoryExW(nullptr, GetProfileDirectory().c_str(), nullptr);

  std::optional<std::vector<BYTE>> data = Encrypt(ToJson(settings));
  if (!data || !WriteFileAtomically(path, *data)) {
    LOG(WARNING) << "Impossible d'enregistrer les réglages";
    return false;
  }
  return true;
}

}  // namespace

void LoadSettings() {
  CEF_REQUIRE_UI_THREAD();
  const std::wstring path = SettingsPath();
  if (path.empty()) {
    return;
  }
  std::optional<std::vector<BYTE>> data = ReadFileBytes(path);
  if (!data) {
    return;  // Premier lancement : réglages par défaut.
  }
  std::optional<std::string> json = Decrypt(*data);
  if (!json) {
    LOG(WARNING) << "Réglages illisibles, valeurs par défaut utilisées";
    return;
  }
  MutableSettings() = FromJson(*json);
}

const Settings& CurrentSettings() {
  CEF_REQUIRE_UI_THREAD();
  return MutableSettings();
}

bool SetSearchEngine(std::string_view id) {
  CEF_REQUIRE_UI_THREAD();
  if (!FindSearchEngine(id)) {
    return false;
  }
  Settings& settings = MutableSettings();
  settings.search_engine = std::string(id);
  return SaveSettings(settings);
}

}  // namespace gotthard
