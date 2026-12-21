#pragma once

#include <string>

namespace gotthard {

// Fenêtre principale : barre du haut (onglets + adresse, en HTML), puis la
// page de l'onglet actif. La palette de commandes (Ctrl+K) s'affiche
// par-dessus. Construite avec le framework Views de CEF.
class MainWindow {
 public:
  // Crée et affiche la fenêtre avec un premier onglet. À appeler sur le
  // thread UI de CEF.
  static void Create(const std::string& start_url);

  MainWindow() = delete;
};

}  // namespace gotthard
