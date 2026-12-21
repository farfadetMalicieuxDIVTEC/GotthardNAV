#pragma once

#include <string>

#include "include/cef_client.h"
#include "include/views/cef_textfield.h"

namespace gotthard {

// Remplace le texte d'un champ. Contrairement à CefTextfield::SetText(),
// accepte aussi un texte vide (SetText("") est refusé par CEF).
void SetTextfieldText(CefRefPtr<CefTextfield> textfield, const std::string& text);

// Fenêtre principale : barre d'adresse en haut, vue Blink en dessous.
// Construite avec le framework Views de CEF.
class MainWindow {
 public:
  // Identifiants des vues, pour les retrouver avec CefView::GetViewForID().
  static constexpr int kAddressBarId = 1;
  static constexpr int kBrowserViewId = 2;

  // Crée et affiche la fenêtre. À appeler sur le thread UI de CEF.
  static void Create(CefRefPtr<CefClient> client, const std::string& start_url);

  MainWindow() = delete;
};

}  // namespace gotthard
