#pragma once

#include "include/views/cef_panel.h"

#include "core/tab_manager.h"

namespace gotthard {

// Barre d'onglets (Views CEF) : un bouton par onglet, un bouton × pour le
// fermer, et un bouton + pour en ouvrir un nouveau.
// Volontairement simple : elle sera remplacée par l'UI HTML à l'étape 3.
class TabStrip {
 public:
  // Crée le panneau vide de la barre d'onglets.
  static CefRefPtr<CefPanel> Create(CefRefPtr<TabManager> tab_manager);

  // Reconstruit les boutons à partir de l'état du TabManager.
  static void Update(CefRefPtr<CefPanel> panel,
                     CefRefPtr<TabManager> tab_manager);

  TabStrip() = delete;
};

}  // namespace gotthard
