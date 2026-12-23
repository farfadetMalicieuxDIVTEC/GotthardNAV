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
# Interface (ui/) : TypeScript compilé, puis tous les fichiers intégrés dans
# gotthard.dll et servis par gotthard://ui/ (aucun fichier sur le disque).
#
set(UI_DIR "${CMAKE_CURRENT_SOURCE_DIR}/ui")
set(UI_DIST "${CMAKE_CURRENT_BINARY_DIR}/ui-dist")

find_program(NODE_EXECUTABLE node REQUIRED)
find_program(NPM_EXECUTABLE NAMES npm.cmd npm REQUIRED)

# Installe TypeScript (version figée par ui/package-lock.json) si besoin.
if(NOT EXISTS "${UI_DIR}/node_modules/typescript/bin/tsc")
  message(STATUS "Installation des dépendances de ui/ (npm ci)...")
  execute_process(
    COMMAND "${NPM_EXECUTABLE}" ci --no-audit --no-fund
    WORKING_DIRECTORY "${UI_DIR}"
    RESULT_VARIABLE npm_result)
  if(NOT npm_result EQUAL 0)
    message(FATAL_ERROR "npm ci a échoué dans ui/")
  endif()
endif()

set(UI_TS_SOURCES
  ui/src/bridge.ts
  ui/src/commands.ts
  ui/src/palette.ts
  ui/src/safe.ts
  ui/src/toolbar.ts
)
set(UI_JS_OUTPUTS
  "${UI_DIST}/bridge.js"
  "${UI_DIST}/commands.js"
  "${UI_DIST}/palette.js"
  "${UI_DIST}/safe.js"
  "${UI_DIST}/toolbar.js"
)
add_custom_command(
  OUTPUT ${UI_JS_OUTPUTS}
  COMMAND "${NODE_EXECUTABLE}" "${UI_DIR}/node_modules/typescript/bin/tsc"
          -p "${UI_DIR}/tsconfig.json" --outDir "${UI_DIST}"
  DEPENDS ${UI_TS_SOURCES} ui/tsconfig.json
  COMMENT "Compilation du TypeScript de l'interface"
  VERBATIM)

# SECURITY: liste blanche des fichiers servis par gotthard://ui/.
# Format : chemin_servi|chemin_sur_disque
set(UI_EMBEDDED_FILES
  "toolbar.html|${UI_DIR}/toolbar.html"
  "palette.html|${UI_DIR}/palette.html"
  "safe.html|${UI_DIR}/safe.html"
  "style.css|${UI_DIR}/style.css"
  "bridge.js|${UI_DIST}/bridge.js"
  "commands.js|${UI_DIST}/commands.js"
  "palette.js|${UI_DIST}/palette.js"
  "safe.js|${UI_DIST}/safe.js"
  "toolbar.js|${UI_DIST}/toolbar.js"
)
set(UI_LIST_FILE "${CMAKE_CURRENT_BINARY_DIR}/ui_files.txt")
string(REPLACE ";" "\n" ui_list_content "${UI_EMBEDDED_FILES}")
file(WRITE "${UI_LIST_FILE}" "${ui_list_content}\n")

set(UI_RESOURCES_CC "${CMAKE_CURRENT_BINARY_DIR}/ui_resources_data.cc")
add_custom_command(
  OUTPUT "${UI_RESOURCES_CC}"
  COMMAND "${CMAKE_COMMAND}" -DLIST_FILE=${UI_LIST_FILE}
          -DOUTPUT=${UI_RESOURCES_CC}
          -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/embed_ui.cmake"
  DEPENDS ${UI_JS_OUTPUTS} ui/toolbar.html ui/palette.html ui/safe.html ui/style.css
          cmake/embed_ui.cmake "${UI_LIST_FILE}"
  COMMENT "Intégration des fichiers de l'interface"
  VERBATIM)

#
# gotthard : notre code, compilé en DLL chargée par bootstrap.exe
#
set(GOTTHARD_SOURCES
  core/address_input.cc
  core/address_input.h
  core/app.cc
  core/app.h
  core/client.cc
  core/client.h
  core/dom_snapshot.cc
  core/dom_snapshot.h
  core/lifetime.cc
  core/lifetime.h
  core/main_win.cc
  core/main_window.cc
  core/main_window.h
  core/page_closer.cc
  core/page_closer.h
  core/page_pauser.cc
  core/page_pauser.h
  core/paths.cc
  core/paths.h
  core/safe_engine_host.cc
  core/safe_engine_host.h
  core/safe_engine_ipc.cc
  core/safe_engine_ipc.h
  core/safe_session.cc
  core/safe_session.h
  core/sandbox_launcher.cc
  core/sandbox_launcher.h
  core/search_engines.cc
  core/search_engines.h
  core/settings.cc
  core/settings.h
  core/snapshot_writer.cc
  core/snapshot_writer.h
  core/tab_manager.cc
  core/tab_manager.h
  core/ui_bridge.cc
  core/ui_bridge.h
  core/ui_client.cc
  core/ui_client.h
  core/ui_resources.cc
  core/ui_resources.h
  core/ui_router.h
  core/url_input.cc
  core/url_input.h
  "${UI_RESOURCES_CC}"
)

add_library(gotthard SHARED ${GOTTHARD_SOURCES})
SET_LIBRARY_TARGET_PROPERTIES(gotthard)
add_dependencies(gotthard libcef_dll_wrapper)
target_include_directories(gotthard PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(gotthard
  libcef_lib
  libcef_dll_wrapper
  ${CEF_STANDARD_LIBS}
  shell32.lib  # SHGetKnownFolderPath, SHCreateDirectoryExW
  ole32.lib    # CoTaskMemFree
  crypt32.lib  # DPAPI (CryptProtectData) pour les réglages chiffrés
  userenv.lib  # AppContainer (sandbox du safe-engine)
)

# Copie des binaires et ressources CEF à côté de gotthard.dll.
COPY_FILES(gotthard "${CEF_BINARY_FILES}" "${CEF_BINARY_DIR_RELEASE}" "${CEF_TARGET_OUT_DIR}")
COPY_FILES(gotthard "${CEF_RESOURCE_FILES}" "${CEF_RESOURCE_DIR}" "${CEF_TARGET_OUT_DIR}")

# bootstrap.exe renommé en gotthard.exe : il charge gotthard.dll.
COPY_SINGLE_FILE(gotthard "${CEF_BINARY_DIR_RELEASE}/bootstrap.exe" "${CEF_TARGET_OUT_DIR}/gotthard.exe")

# Droits nécessaires à la sandbox Windows (processus isolés « LPAC »).
# Concerne aussi gotthard-safe.exe, lancé en LPAC (core/sandbox_launcher.cc).
SET_LPAC_ACLS(gotthard)

# --- safe-engine (Rust) ----------------------------------------------------
# Compilé par cargo (dépendances figées dans safe-engine/Cargo.lock), puis
# copié à côté de gotthard.exe. Voir docs/0003-safe-engine-sandbox.md.
find_program(CARGO_EXECUTABLE cargo HINTS "$ENV{USERPROFILE}/.cargo/bin" REQUIRED)
set(SAFE_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/safe-engine")
set(SAFE_ENGINE_TARGET_DIR "${CMAKE_BINARY_DIR}/safe-engine-target")
set(SAFE_ENGINE_OUT "${SAFE_ENGINE_TARGET_DIR}/$<IF:$<CONFIG:Debug>,debug,release>")
add_custom_target(safe_engine ALL
  COMMAND "${CMAKE_COMMAND}" -E env "CARGO_TARGET_DIR=${SAFE_ENGINE_TARGET_DIR}"
          "${CARGO_EXECUTABLE}" build --locked --profile $<IF:$<CONFIG:Debug>,dev,release>
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different
          "${SAFE_ENGINE_OUT}/gotthard-safe.exe" "${CEF_TARGET_OUT_DIR}/gotthard-safe.exe"
  # Outil de test uniquement (tests/safe_engine_test.cc), jamais distribué.
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different
          "${SAFE_ENGINE_OUT}/gotthard-sandbox-probe.exe" "${CEF_TARGET_OUT_DIR}/gotthard-sandbox-probe.exe"
  WORKING_DIRECTORY "${SAFE_ENGINE_DIR}"
  COMMENT "Compilation du safe-engine (Rust)"
  VERBATIM
)
add_dependencies(gotthard safe_engine)

# --- Tests ---------------------------------------------------------------
# Tests du code C++ pur (sans CEF) : analyse de la barre d'adresse et URLs
# de recherche. Pas de framework de test (aucune dépendance) : voir
# tests/address_input_test.cc. Lancer avec : ctest --test-dir build
enable_testing()
add_executable(gotthard_tests
  tests/address_input_test.cc
  core/address_input.cc
  core/search_engines.cc
)
target_include_directories(gotthard_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(gotthard_tests PRIVATE /W4 /WX /utf-8 /std:c++20 /EHsc)
add_test(NAME address_input COMMAND gotthard_tests)

# Mode lecture : nettoyage de la page copiée (C++ pur aussi).
add_executable(gotthard_snapshot_tests
  tests/snapshot_writer_test.cc
  core/snapshot_writer.cc
)
target_include_directories(gotthard_snapshot_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(gotthard_snapshot_tests PRIVATE /W4 /WX /utf-8 /std:c++20 /EHsc)
add_test(NAME snapshot_writer COMMAND gotthard_snapshot_tests)

# Safe-engine : tests Rust (format IPC...) et test de la sandbox (le moteur
# et la sonde sont réellement lancés dans l'AppContainer).
add_test(NAME safe_engine_rust
  COMMAND "${CMAKE_COMMAND}" -E env "CARGO_TARGET_DIR=${SAFE_ENGINE_TARGET_DIR}"
          "${CARGO_EXECUTABLE}" test --locked
  WORKING_DIRECTORY "${SAFE_ENGINE_DIR}")
add_executable(gotthard_safe_engine_test
  tests/safe_engine_test.cc
  core/safe_engine_ipc.cc
  core/sandbox_launcher.cc
)
target_include_directories(gotthard_safe_engine_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_options(gotthard_safe_engine_test PRIVATE /W4 /WX /utf-8 /std:c++20 /EHsc)
target_compile_definitions(gotthard_safe_engine_test PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(gotthard_safe_engine_test userenv.lib ws2_32.lib)
add_dependencies(gotthard_safe_engine_test safe_engine gotthard)
add_test(NAME safe_engine_sandbox COMMAND gotthard_safe_engine_test)
