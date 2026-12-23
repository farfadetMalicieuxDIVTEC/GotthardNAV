#pragma once

#include <memory>
#include <string>
#include <vector>

#include "include/cef_browser.h"
#include "include/cef_client.h"
#include "include/views/cef_browser_view.h"

#include "core/dom_snapshot.h"
#include "core/page_closer.h"
#include "core/page_pauser.h"
#include "core/safe_session.h"

namespace gotthard {

// Page de la vue Blink : ouverte, ou fermée pour libérer sa mémoire (ou plantée).
enum class PageLife { kOpen, kClosing, kClosed };

// Un onglet : une vue Blink, et une vue sûre (safe-engine) créée à la
// première bascule (bouton bouclier ou mode lecture).
struct Tab {
  int id = 0;                          // Identifiant gotthard (1, 2, 3, ...).
  int browser_id = 0;                  // Identifiant CEF, connu après création.
  CefRefPtr<CefBrowserView> view;      // Vue Blink de l'onglet.
  std::string page_id;                 // Page de la vue Blink, pour le PagePauser.
  std::string url;                     // Adresse dans la vue Blink, sans identifiants (vide : nouvel onglet).
  std::string title;                   // Titre dans la vue Blink, peut être vide.
  CefRefPtr<SafeSession> safe;         // Vue sûre, ou nullptr.
  bool safe_active = false;            // true : la vue sûre est affichée.
  bool paused = false;                 // Page de la vue Blink en pause (vue cachée).
  int close_id = 0;                    // Compte à rebours en cours avant sa fermeture.
  PageLife life = PageLife::kOpen;     // Fermée : à recharger au retour.
  PageState closed_state;              // État de la page juste avant sa fermeture.
  bool typed = false;                  // L'utilisateur a écrit dans cette page...
  bool typed_before = false;           // ... ou dans une autre page de cet onglet.
  int copy_after_load = 0;             // « Recharger » en lecture : copie à demander ensuite.

  // Adresse et titre de la vue affichée.
  const std::string& shown_url() const { return safe_active && safe ? safe->url() : url; }
  const std::string& shown_title() const { return safe_active && safe ? safe->title() : title; }
  // La page de la vue sûre est aussi celle de la vue normale : on peut donc la
  // copier pour le mode lecture.
  bool can_read() const { return safe && safe->url() == url; }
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
  // L'onglet a basculé entre vue normale et vue sûre.
  virtual void OnViewSwitched(const Tab& tab) = 0;
  // Nouvelle image de la vue sûre de cet onglet.
  virtual void OnSafeFrameReady(const Tab& tab) = 0;
  // Plus aucun onglet : la fenêtre doit se fermer.
  virtual void OnAllTabsClosed() = 0;

 protected:
  ~TabManagerObserver() = default;
};

// Gère la liste des onglets d'une fenêtre. Indépendant de l'interface :
// l'UI (Views aujourd'hui, HTML à l'étape 3) ne fait qu'appeler ces méthodes
// et réagir aux notifications de l'observateur.
// Toutes les méthodes s'appellent sur le thread UI de CEF.
class TabManager : public virtual CefBaseRefCounted, public SafeSessionObserver {
 public:
  explicit TabManager(TabManagerObserver* observer);

  void SetClient(CefRefPtr<CefClient> client);
  // Sert à mettre en pause les pages cachées. À donner avant le premier onglet.
  void SetPagePauser(std::unique_ptr<PagePauser> pauser);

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
  // En mode lecture : recharge la page de la vue normale, puis la recopie.
  void ReloadActiveTab();
  void GoBackInActiveTab();
  void GoForwardInActiveTab();
  // Bouclier : bascule l'onglet actif entre vue normale et vue sûre (ouverte en
  // mode lecture). Retourne un message d'erreur (texte pour l'utilisateur), ou
  // une chaîne vide.
  std::string ToggleSafeView();
  // Vue sûre en mode lecture : copie, sans script, de la page de la vue
  // normale. Même valeur de retour.
  std::string OpenReaderView();
  // Vue sûre en mode sûr : page retéléchargée sans cookies ni session. Même
  // valeur de retour.
  std::string OpenSafeView();
  // Vue sûre de l'onglet actif, si elle est affichée.
  SafeSession* GetActiveSafeSession();

  // Taille de la vue sûre (partagée par tous les onglets) : mémorisée pour
  // les sessions créées plus tard, appliquée à la session active.
  void SetSafeViewport(int width, int height, int scale);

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
  // Nouvelle page, ou nouveau cadre dans la page. `from_history` : page
  // précédente ou suivante.
  void OnDocumentStarted(CefRefPtr<CefBrowser> browser,
                         CefRefPtr<CefFrame> frame,
                         bool from_history);
  void OnLoadingChanged(CefRefPtr<CefBrowser> browser, bool loading);
  // L'utilisateur écrit dans un champ de la page.
  void OnUserTyped(CefRefPtr<CefBrowser> browser);
  // État d'un cadre d'une page à fermer (demandé ou non).
  void OnPageStateReceived(CefRefPtr<CefBrowser> browser,
                           bool main_frame,
                           const PageState& state);
  // Le processus de la page s'est arrêté : page fermée, ou plantée.
  void OnPageGone(CefRefPtr<CefBrowser> browser);
  // Copie de la page `url` pour le mode lecture (demandée ou non).
  void OnSnapshotReceived(CefRefPtr<CefBrowser> browser,
                          const std::string& url,
                          const DomSnapshot& snapshot);
  // Retourne la valeur à renvoyer depuis CefLifeSpanHandler::DoClose().
  bool OnDoClose(CefRefPtr<CefBrowser> browser);
  void OnBrowserClosed(CefRefPtr<CefBrowser> browser);

  // SafeSessionObserver
  void OnSafeSessionChanged(int tab_id) override;
  void OnSafeFrameReady(int tab_id) override;

  int safe_width_ = 0;
  int safe_height_ = 0;
  int safe_scale_ = 100;

 private:
  Tab* FindTab(int tab_id);
  Tab* FindTabByBrowser(CefRefPtr<CefBrowser> browser);
  CefRefPtr<CefBrowser> GetActiveBrowser();
  SafeSession* EnsureSafeSession(Tab& tab);
  void ShowSafeView(Tab& tab);
  void RequestSnapshot(Tab& tab);
  void ReloadThenCopy(Tab& tab);
  void CopyReloadedPage(int tab_id, int copy_id, bool even_if_loading);
  void SyncPage(Tab& tab);
  void UpdatePause(Tab& tab);
  void PauseNewDocument(int tab_id);
  void StartCloseTimer(Tab& tab);
  void CancelClose(Tab& tab);
  void PrepareClose(int tab_id, int close_id);
  void CloseHiddenPage(int tab_id, int close_id);
  void RemoveTab(int tab_id);

  TabManagerObserver* observer_;  // Mis à nullptr par Shutdown().
  CefRefPtr<CefClient> client_;
  std::unique_ptr<PagePauser> pauser_;
  std::vector<Tab> tabs_;
  int active_id_ = 0;
  int next_id_ = 1;
  bool closing_window_ = false;   // La fenêtre entière est en train de fermer.
  bool shut_down_ = false;

  IMPLEMENT_REFCOUNTING(TabManager);
};

}  // namespace gotthard
