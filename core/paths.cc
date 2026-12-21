#include "core/paths.h"

#include <windows.h>

#include <shlobj.h>

namespace gotthard {

std::wstring GetProfileDirectory() {
  PWSTR local_app_data = nullptr;
  std::wstring result;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_DEFAULT,
                                     nullptr, &local_app_data))) {
    result = std::wstring(local_app_data) + L"\\gotthard\\Profile";
  }
  CoTaskMemFree(local_app_data);
  return result;
}

}  // namespace gotthard
