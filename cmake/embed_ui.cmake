# Génère un fichier C++ contenant les fichiers de l'interface (HTML, CSS, JS)
# sous forme de tableaux d'octets, intégrés ensuite dans gotthard.dll.
#
# Usage : cmake -DLIST_FILE=<liste> -DOUTPUT=<fichier.cc> -P embed_ui.cmake
# La liste contient une ligne "chemin_servi|chemin_sur_disque" par fichier.

if(NOT LIST_FILE OR NOT OUTPUT)
  message(FATAL_ERROR "LIST_FILE et OUTPUT sont requis")
endif()

file(STRINGS "${LIST_FILE}" entries)

set(content "// Fichier généré par cmake/embed_ui.cmake : ne pas modifier.\n")
string(APPEND content "#include \"core/ui_resources.h\"\n\nnamespace gotthard {\n\nnamespace {\n\n")

set(table "")
set(index 0)
foreach(entry IN LISTS entries)
  string(REPLACE "|" ";" parts "${entry}")
  list(GET parts 0 served_path)
  list(GET parts 1 disk_path)

  if(NOT EXISTS "${disk_path}")
    message(FATAL_ERROR "Fichier de l'interface introuvable : ${disk_path}")
  endif()

  get_filename_component(ext "${served_path}" LAST_EXT)
  if(ext STREQUAL ".html")
    set(mime "text/html")
  elseif(ext STREQUAL ".css")
    set(mime "text/css")
  elseif(ext STREQUAL ".js")
    set(mime "text/javascript")
  else()
    message(FATAL_ERROR "Type de fichier non prévu : ${served_path}")
  endif()

  file(SIZE "${disk_path}" size)
  file(READ "${disk_path}" hex HEX)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${hex}")
  # Un octet nul en plus : évite un tableau vide (la taille reste exacte).
  string(APPEND content "const unsigned char kFile${index}[] = {${bytes}0x00};\n")
  string(APPEND table "    {\"${served_path}\", \"${mime}\", kFile${index}, ${size}},\n")
  math(EXPR index "${index} + 1")
endforeach()

string(APPEND content "\n}  // namespace\n\nconst EmbeddedUiFile kEmbeddedUiFiles[] = {\n${table}};\n")
string(APPEND content "const size_t kEmbeddedUiFileCount = ${index};\n\n}  // namespace gotthard\n")

# N'écrit que si le contenu a changé (évite de tout recompiler).
file(WRITE "${OUTPUT}.tmp" "${content}")
file(COPY_FILE "${OUTPUT}.tmp" "${OUTPUT}" ONLY_IF_DIFFERENT)
file(REMOVE "${OUTPUT}.tmp")
