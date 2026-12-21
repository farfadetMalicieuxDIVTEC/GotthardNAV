#pragma once

#include <string>

namespace gotthard {

// Dossier du profil : %LOCALAPPDATA%\gotthard\Profile.
// Retourne une chaîne vide en cas d'échec.
std::wstring GetProfileDirectory();

}  // namespace gotthard
