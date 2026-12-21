#pragma once

#include <string>

#include "include/views/cef_textfield.h"

namespace gotthard {

// Remplace le texte d'un champ. Contrairement à CefTextfield::SetText(),
// accepte aussi un texte vide (SetText("") est refusé par CEF).
void SetTextfieldText(CefRefPtr<CefTextfield> textfield, const std::string& text);

// Fenêtre principale : barre d'onglets, barre d'adresse, puis la page de
// l'onglet actif. Construite avec le framework Views de CEF.
class MainWindow {
 public:
  // Crée et affiche la fenêtre avec un premier onglet. À appeler sur le
  // thread UI de CEF.
  static void Create(const std::string& start_url);

  MainWindow() = delete;
};

}  // namespace gotthard
