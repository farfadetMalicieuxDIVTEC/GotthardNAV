#include "core/sandbox_launcher.h"

#include <userenv.h>  // CreateAppContainerProfile

#include <vector>

namespace gotthard {

namespace {

// Nom de l'AppContainer (profil Windows créé une fois, puis réutilisé).
constexpr wchar_t kAppContainerName[] = L"gotthard.safeengine";

// SECURITY: mémoire maximale du moteur.
constexpr SIZE_T kMemoryLimit = 512u * 1024u * 1024u;

// Taille souhaitée des tubes (une image passe en quelques écritures).
constexpr DWORD kPipeBufferSize = 1024 * 1024;

std::wstring Describe(const wchar_t* what, DWORD code) {
  return std::wstring(what) + L" (erreur " + std::to_wstring(code) + L")";
}

// SID libéré automatiquement.
class AppContainerSid {
 public:
  AppContainerSid() = default;
  ~AppContainerSid() {
    if (sid_) {
      FreeSid(sid_);
    }
  }
  AppContainerSid(const AppContainerSid&) = delete;
  AppContainerSid& operator=(const AppContainerSid&) = delete;

  PSID* Receive() { return &sid_; }
  PSID Get() const { return sid_; }

 private:
  PSID sid_ = nullptr;
};

// Liste d'attributs de création de processus, libérée automatiquement.
class AttributeList {
 public:
  explicit AttributeList(DWORD count) {
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, count, 0, &size);
    buffer_.resize(size);
    if (InitializeProcThreadAttributeList(Get(), count, 0, &size)) {
      initialized_ = true;
    }
  }
  ~AttributeList() {
    if (initialized_) {
      DeleteProcThreadAttributeList(Get());
    }
  }
  AttributeList(const AttributeList&) = delete;
  AttributeList& operator=(const AttributeList&) = delete;

  bool initialized() const { return initialized_; }
  LPPROC_THREAD_ATTRIBUTE_LIST Get() {
    return reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer_.data());
  }
  bool Set(DWORD_PTR attribute, void* value, SIZE_T size) {
    return UpdateProcThreadAttribute(Get(), 0, attribute, value, size, nullptr,
                                     nullptr) != FALSE;
  }

 private:
  std::vector<char> buffer_;
  bool initialized_ = false;
};

// SECURITY: AppContainer sans capacité. Les capacités (internetClient,
// documentsLibrary...) donneraient des droits : on n'en donne aucune.
bool GetAppContainerSid(AppContainerSid* sid, std::wstring* error) {
  HRESULT result = CreateAppContainerProfile(
      kAppContainerName, L"gotthard safe-engine",
      L"Moteur de rendu sans JavaScript de gotthard", nullptr, 0,
      sid->Receive());
  if (result == HRESULT_FROM_WIN32(ERROR_ALREADY_EXISTS)) {
    result = DeriveAppContainerSidFromAppContainerName(kAppContainerName,
                                                        sid->Receive());
  }
  if (FAILED(result)) {
    *error = Describe(L"AppContainer impossible à créer",
                      static_cast<DWORD>(result));
    return false;
  }
  return true;
}

// SECURITY: job object qui limite ce que le processus peut faire.
UniqueHandle CreateSandboxJob(std::wstring* error) {
  UniqueHandle job(CreateJobObjectW(nullptr, nullptr));
  if (!job.IsValid()) {
    *error = Describe(L"Job impossible à créer", GetLastError());
    return UniqueHandle();
  }

  JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits = {};
  limits.BasicLimitInformation.LimitFlags =
      JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |      // tué si gotthard se ferme
      JOB_OBJECT_LIMIT_ACTIVE_PROCESS |         // aucun sous-processus
      JOB_OBJECT_LIMIT_PROCESS_MEMORY |         // mémoire limitée
      JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;  // pas de boîte d'erreur
  limits.BasicLimitInformation.ActiveProcessLimit = 1;
  limits.ProcessMemoryLimit = kMemoryLimit;
  if (!SetInformationJobObject(job.Get(), JobObjectExtendedLimitInformation,
                               &limits, sizeof(limits))) {
    *error = Describe(L"Limites du job refusées", GetLastError());
    return UniqueHandle();
  }

  JOBOBJECT_BASIC_UI_RESTRICTIONS ui = {};
  ui.UIRestrictionsClass =
      JOB_OBJECT_UILIMIT_DESKTOP | JOB_OBJECT_UILIMIT_DISPLAYSETTINGS |
      JOB_OBJECT_UILIMIT_EXITWINDOWS | JOB_OBJECT_UILIMIT_GLOBALATOMS |
      JOB_OBJECT_UILIMIT_HANDLES | JOB_OBJECT_UILIMIT_READCLIPBOARD |
      JOB_OBJECT_UILIMIT_SYSTEMPARAMETERS | JOB_OBJECT_UILIMIT_WRITECLIPBOARD;
  if (!SetInformationJobObject(job.Get(), JobObjectBasicUIRestrictions, &ui,
                               sizeof(ui))) {
    *error = Describe(L"Restrictions d'interface du job refusées",
                      GetLastError());
    return UniqueHandle();
  }
  return job;
}

// Crée un tube dont seule l'extrémité `child_end` peut être héritée.
bool CreatePipePair(bool child_reads,
                    UniqueHandle* child_end,
                    UniqueHandle* parent_end,
                    std::wstring* error) {
  SECURITY_ATTRIBUTES attributes = {sizeof(attributes), nullptr, TRUE};
  HANDLE read_end = nullptr;
  HANDLE write_end = nullptr;
  if (!CreatePipe(&read_end, &write_end, &attributes, kPipeBufferSize)) {
    *error = Describe(L"Tube impossible à créer", GetLastError());
    return false;
  }
  child_end->Reset(child_reads ? read_end : write_end);
  parent_end->Reset(child_reads ? write_end : read_end);
  if (!SetHandleInformation(parent_end->Get(), HANDLE_FLAG_INHERIT, 0)) {
    *error = Describe(L"Tube : héritage non désactivé", GetLastError());
    return false;
  }
  return true;
}

// Dossier qui contient l'exécutable (dossier de travail du processus).
std::wstring DirectoryOf(const std::wstring& path) {
  const size_t slash = path.find_last_of(L"\\/");
  return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

// SECURITY: environnement minimal. Le moteur ne voit ni les variables de
// l'utilisateur, ni son PATH. Seules ces variables sont copiées :
//   - SystemRoot : nécessaire au chargement des DLL système ;
//   - LOCALAPPDATA : Windows en a besoin pour créer un processus AppContainer
//     (sinon CreateProcess échoue avec ERROR_ENVVAR_NOT_FOUND). Il la remplace
//     lui-même par le dossier privé de l'AppContainer.
std::wstring MinimalEnvironment() {
  static constexpr const wchar_t* kKept[] = {L"SystemRoot", L"LOCALAPPDATA"};
  std::wstring environment;
  for (const wchar_t* name : kKept) {
    wchar_t value[MAX_PATH] = {};
    const DWORD length = GetEnvironmentVariableW(name, value, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
      environment += std::wstring(name) + L"=" + value;
      environment.push_back(L'\0');
    }
  }
  environment.push_back(L'\0');
  return environment;
}

}  // namespace

std::optional<SandboxedProcess> LaunchSandboxedProcess(
    const std::wstring& exe_path,
    const std::wstring& arguments,
    std::wstring* error) {
  AppContainerSid sid;
  if (!GetAppContainerSid(&sid, error)) {
    return std::nullopt;
  }

  SandboxedProcess result;
  result.job = CreateSandboxJob(error);
  if (!result.job.IsValid()) {
    return std::nullopt;
  }

  UniqueHandle child_stdin;
  UniqueHandle child_stdout;
  if (!CreatePipePair(true, &child_stdin, &result.to_child, error) ||
      !CreatePipePair(false, &child_stdout, &result.from_child, error)) {
    return std::nullopt;
  }

  AttributeList attributes(5);
  if (!attributes.initialized()) {
    *error = Describe(L"Attributs de processus indisponibles", GetLastError());
    return std::nullopt;
  }

  // SECURITY (1) : AppContainer sans capacité.
  SECURITY_CAPABILITIES capabilities = {};
  capabilities.AppContainerSid = sid.Get();

  // SECURITY (2) : « LPAC » (Less Privileged AppContainer). Le processus n'a
  // même pas les droits accordés à toutes les applications du Store ; il ne
  // peut lire que les dossiers explicitement ouverts aux LPAC (le dossier de
  // gotthard, voir SET_LPAC_ACLS dans CMakeLists.txt, et Windows).
  DWORD lpac = PROCESS_CREATION_ALL_APPLICATION_PACKAGES_OPT_OUT;

  // SECURITY (3) : seuls ces deux tubes sont hérités, aucune autre poignée.
  HANDLE inherited[2] = {child_stdin.Get(), child_stdout.Get()};

  // SECURITY (4) : placé dans le job dès sa création (pas d'intervalle où il
  // tournerait sans limites).
  HANDLE jobs[1] = {result.job.Get()};

  // SECURITY (5) : protections contre l'exploitation d'une faille.
  DWORD64 mitigations =
      PROCESS_CREATION_MITIGATION_POLICY_WIN32K_SYSTEM_CALL_DISABLE_ALWAYS_ON |
      PROCESS_CREATION_MITIGATION_POLICY_PROHIBIT_DYNAMIC_CODE_ALWAYS_ON |
      PROCESS_CREATION_MITIGATION_POLICY_BLOCK_NON_MICROSOFT_BINARIES_ALWAYS_ON |
      PROCESS_CREATION_MITIGATION_POLICY_STRICT_HANDLE_CHECKS_ALWAYS_ON |
      PROCESS_CREATION_MITIGATION_POLICY_EXTENSION_POINT_DISABLE_ALWAYS_ON |
      PROCESS_CREATION_MITIGATION_POLICY_FONT_DISABLE_ALWAYS_ON |
      PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_REMOTE_ALWAYS_ON |
      PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_NO_LOW_LABEL_ALWAYS_ON |
      PROCESS_CREATION_MITIGATION_POLICY_IMAGE_LOAD_PREFER_SYSTEM32_ALWAYS_ON |
      PROCESS_CREATION_MITIGATION_POLICY_HEAP_TERMINATE_ALWAYS_ON |
      PROCESS_CREATION_MITIGATION_POLICY_BOTTOM_UP_ASLR_ALWAYS_ON |
      PROCESS_CREATION_MITIGATION_POLICY_HIGH_ENTROPY_ASLR_ALWAYS_ON |
      PROCESS_CREATION_MITIGATION_POLICY_FORCE_RELOCATE_IMAGES_ALWAYS_ON;

  if (!attributes.Set(PROC_THREAD_ATTRIBUTE_SECURITY_CAPABILITIES,
                      &capabilities, sizeof(capabilities)) ||
      !attributes.Set(PROC_THREAD_ATTRIBUTE_ALL_APPLICATION_PACKAGES_POLICY,
                      &lpac, sizeof(lpac)) ||
      !attributes.Set(PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                      sizeof(inherited)) ||
      !attributes.Set(PROC_THREAD_ATTRIBUTE_JOB_LIST, jobs, sizeof(jobs)) ||
      !attributes.Set(PROC_THREAD_ATTRIBUTE_MITIGATION_POLICY, &mitigations,
                      sizeof(mitigations))) {
    *error = Describe(L"Attribut de sandbox refusé", GetLastError());
    return std::nullopt;
  }

  STARTUPINFOEXW startup = {};
  startup.StartupInfo.cb = sizeof(startup);
  startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  startup.StartupInfo.hStdInput = child_stdin.Get();
  startup.StartupInfo.hStdOutput = child_stdout.Get();
  startup.StartupInfo.hStdError = nullptr;
  startup.lpAttributeList = attributes.Get();

  std::wstring command_line = L"\"" + exe_path + L"\"";
  if (!arguments.empty()) {
    command_line += L" " + arguments;
  }
  std::wstring environment = MinimalEnvironment();
  const std::wstring directory = DirectoryOf(exe_path);

  PROCESS_INFORMATION info = {};
  if (!CreateProcessW(exe_path.c_str(), command_line.data(), nullptr, nullptr,
                      TRUE,  // limité par PROC_THREAD_ATTRIBUTE_HANDLE_LIST
                      EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW |
                          CREATE_UNICODE_ENVIRONMENT,
                      environment.data(),
                      directory.empty() ? nullptr : directory.c_str(),
                      &startup.StartupInfo, &info)) {
    *error = Describe(L"Processus sandboxé impossible à lancer",
                      GetLastError());
    return std::nullopt;
  }
  CloseHandle(info.hThread);
  result.process.Reset(info.hProcess);
  // child_stdin / child_stdout sont fermés ici (côté gotthard) : seul le
  // processus enfant les garde ouverts.
  return result;
}

}  // namespace gotthard
