#pragma once

#include <cstddef>
#include <memory>
#include <string>

#include "include/cef_client.h"
#include "include/cef_scheme.h"

namespace gotthard {

// Pages de l'interface, servies par le schéma interne gotthard://ui/.
inline constexpr char kUiScheme[] = "gotthard";
inline constexpr char kUiOrigin[] = "gotthard://ui/";
inline constexpr char kToolbarUrl[] = "gotthard://ui/toolbar.html";
inline constexpr char kPaletteUrl[] = "gotthard://ui/palette.html";
inline constexpr char kSafeUrl[] = "gotthard://ui/safe.html";

// Fichier de l'interface intégré dans gotthard.dll à la compilation
// (tableau généré par cmake/embed_ui.cmake).
struct EmbeddedUiFile {
  const char* path;        // ex. "toolbar.html"
  const char* mime_type;   // ex. "text/html"
  const unsigned char* data;
  size_t size;
};
extern const EmbeddedUiFile kEmbeddedUiFiles[];
extern const size_t kEmbeddedUiFileCount;

// Vrai si l'URL est une page de l'interface (gotthard://ui/...).
bool IsUiUrl(const std::string& url);

// Déclare le schéma gotthard:// (à appeler dans tous les processus, depuis
// CefApp::OnRegisterCustomSchemes).
void RegisterUiScheme(CefRawPtr<CefSchemeRegistrar> registrar);

// Installe le serveur de fichiers de gotthard://ui/ (processus principal).
void RegisterUiSchemeHandler();

// SECURITY: seuls les navigateurs dont le client est enregistré ici reçoivent
// les fichiers de l'interface. Une page web ne peut donc pas les charger.
void AddUiClient(CefClient* client);
void RemoveUiClient(CefClient* client);

// Image de la vue sûre affichée (fichier BMP), servie à la page safe.html
// sous gotthard://ui/safe-frame.bmp. nullptr : aucune image.
// Retourne le numéro à donner à la page (0 : aucune image). Il change à chaque
// appel, sinon Chromium réutiliserait une image déjà chargée, peut-être celle
// d'un autre onglet.
int SetSafeFrame(std::shared_ptr<const std::string> bmp);

}  // namespace gotthard
