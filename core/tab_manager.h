#pragma once

#include <string>
#include <vector>

#include "include/cef_browser.h"
#include "include/cef_client.h"
#include "include/views/cef_browser_view.h"

namespace gotthard {

// Un onglet. Pour l'instant une seule vue Blink ; la vue Safe arrivera à
// l'étape 6.
struct Tab {
  int id = 0;                          // Identifiant gotthard (1, 2, 3, ...).
  int browser_id = 0;                  // Identifiant CEF, connu après création.
  CefRefPtr<CefBrowserView> view;      // Vue Blink de l'onglet.
  std::string url;                     // Vide pour un nouvel onglet.
  std::string title;                   // Titre de la page, peut être vide.
};

// Reçoit les changements d'onglets (implémenté par la fenêtre).
class TabManagerObserver {
 public:
  virtual void OnTabCreated(const Tab& tab) = 0;
  // La vue de l'onglet doit être retirée de l'affichage.
  virtual void OnTabRemoved(const Tab& tab) = 0;
  // Titre ou adresse modifiés.
  virtual void OnTabUpdated(const Tab& tab) = 0;
  virtual void OnActiveTabChanged(const Tab* previous, const Tab& active) = 0;
  // Plus aucun onglet : la fenêtre doit se fermer.
  virtual void OnAllTabsClosed() = 0;

 protected:
  ~TabManagerObserver() = default;
};

// Gère la liste des onglets d'une fenêtre. Indépendant de l'interface :
// l'UI (Views aujourd'hui, HTML à l'étape 3) ne fait qu'appeler ces méthodes
// et réagir aux notifications de l'observateur.
// Toutes les méthodes s'appellent sur le thread UI de CEF.
class TabManager : public virtual CefBaseRefCounted {
 public:
  explicit TabManager(TabManagerObserver* observer);

  void SetClient(CefRefPtr<CefClient> client);

  // La fenêtre est détruite : on coupe les liens vers elle. L'application
  // quitte dès que tous les navigateurs sont fermés.
  void Shutdown();

  // Actions de l'utilisateur.
  int CreateTab(const std::string& url, bool activate);
  void CloseTab(int tab_id);
  void CloseActiveTab();
  void ActivateTab(int tab_id);
  void ActivateNextTab(bool forward);
  void LoadInActiveTab(const std::string& url);
  void ReloadActiveTab();
  void GoBackInActiveTab();
  void GoForwardInActiveTab();

  // Fermeture de la fenêtre : demande la fermeture de tous les onglets.
  // Retourne true quand la fenêtre peut effectivement se fermer.
  bool TryCloseAllTabs();

  const std::vector<Tab>& tabs() const { return tabs_; }
  const Tab* GetActiveTab() const;
  int active_tab_id() const { return active_id_; }

  // Événements transmis par le Client.
  void OnBrowserCreated(CefRefPtr<CefBrowser> browser);
  void OnAddressChanged(CefRefPtr<CefBrowser> browser, const std::string& url);
  void OnTitleChanged(CefRefPtr<CefBrowser> browser, const std::string& title);
  // Retourne la valeur à renvoyer depuis CefLifeSpanHandler::DoClose().
  bool OnDoClose(CefRefPtr<CefBrowser> browser);
  void OnBrowserClosed(CefRefPtr<CefBrowser> browser);

 private:
  Tab* FindTab(int tab_id);
  Tab* FindTabByBrowser(CefRefPtr<CefBrowser> browser);
  CefRefPtr<CefBrowser> GetActiveBrowser();
  void RemoveTab(int tab_id);

  TabManagerObserver* observer_;  // Mis à nullptr par Shutdown().
  CefRefPtr<CefClient> client_;
  std::vector<Tab> tabs_;
  int active_id_ = 0;
  int next_id_ = 1;
  bool closing_window_ = false;   // La fenêtre entière est en train de fermer.
  bool shut_down_ = false;

  IMPLEMENT_REFCOUNTING(TabManager);
};

}  // namespace gotthard
