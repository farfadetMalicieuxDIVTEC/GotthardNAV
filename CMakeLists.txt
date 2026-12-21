cmake_minimum_required(VERSION 3.21)

# Type de build par défaut : Debug.
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Debug CACHE STRING "Debug ou Release" FORCE)
endif()

# CEF exige la bibliothèque C++ statique (/MT, /MTd) : on évite que CMake
# ajoute aussi /MD par défaut (avertissement D9025).
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(gotthard LANGUAGES C CXX)

if(NOT WIN32)
  message(FATAL_ERROR "gotthard ne compile pour l'instant que sous Windows.")
endif()

#
# CEF (téléchargé par scripts/fetch-cef.ps1)
#
set(CEF_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/cef")
if(NOT EXISTS "${CEF_ROOT}/cmake/FindCEF.cmake")
  message(FATAL_ERROR
    "CEF introuvable dans third_party/cef. Lance d'abord : .\\scripts\\fetch-cef.ps1")
endif()
list(APPEND CMAKE_MODULE_PATH "${CEF_ROOT}/cmake")
find_package(CEF REQUIRED)

# SECURITY: la sandbox est obligatoire (gotthard.exe = bootstrap.exe de CEF).
if(NOT USE_SANDBOX)
  message(FATAL_ERROR "USE_SANDBOX doit rester activé.")
endif()

# Bibliothèque statique fournie par CEF (wrapper C++ autour de l'API C).
add_subdirectory(${CEF_LIBCEF_DLL_WRAPPER_PATH} libcef_dll_wrapper)

# La distribution « minimal » de CEF ne contient que des binaires Release.
# Ils servent aussi pour notre build Debug (seul notre code est en Debug).
ADD_LOGICAL_TARGET("libcef_lib" "${CEF_LIB_RELEASE}" "${CEF_LIB_RELEASE}")

# Sortie dans build/<Debug|Release>/
SET_CEF_TARGET_OUT_DIR()

#
# gotthard : notre code, compilé en DLL chargée par bootstrap.exe
#
set(GOTTHARD_SOURCES
  core/app.cc
  core/app.h
  core/client.cc
  core/client.h
  core/main_win.cc
  core/main_window.cc
  core/main_window.h
  core/tab_manager.cc
  core/tab_manager.h
  core/tab_strip.cc
  core/tab_strip.h
  core/url_input.cc
  core/url_input.h
)

add_library(gotthard SHARED ${GOTTHARD_SOURCES})
SET_LIBRARY_TARGET_PROPERTIES(gotthard)
add_dependencies(gotthard libcef_dll_wrapper)
target_include_directories(gotthard PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(gotthard
  libcef_lib
  libcef_dll_wrapper
  ${CEF_STANDARD_LIBS}
  shell32.lib  # SHGetKnownFolderPath
  ole32.lib    # CoTaskMemFree
)

# Copie des binaires et ressources CEF à côté de gotthard.dll.
COPY_FILES(gotthard "${CEF_BINARY_FILES}" "${CEF_BINARY_DIR_RELEASE}" "${CEF_TARGET_OUT_DIR}")
COPY_FILES(gotthard "${CEF_RESOURCE_FILES}" "${CEF_RESOURCE_DIR}" "${CEF_TARGET_OUT_DIR}")

# bootstrap.exe renommé en gotthard.exe : il charge gotthard.dll.
COPY_SINGLE_FILE(gotthard "${CEF_BINARY_DIR_RELEASE}/bootstrap.exe" "${CEF_TARGET_OUT_DIR}/gotthard.exe")

# Droits nécessaires à la sandbox Windows (processus isolés « LPAC »).
SET_LPAC_ACLS(gotthard)
