#include "core/tab_manager.h"

#include <algorithm>
#include <set>
#include <utility>

#include "include/base/cef_callback.h"
#include "include/cef_navigation_entry.h"
#include "include/views/cef_browser_view_delegate.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/wrapper/cef_helpers.h"

#include "core/lifetime.h"
#include "core/url_input.h"

namespace gotthard {

namespace {

// Vue Blink : style « Alloy », c'est-à-dire sans aucune interface Chrome
// (pas de barre d'outils, de menus ni de raccourcis Chrome).
class BrowserViewDelegate : public CefBrowserViewDelegate {
 public:
  BrowserViewDelegate() = default;

  cef_runtime_style_t GetBrowserRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }

 private:
  IMPLEMENT_REFCOUNTING(BrowserViewDelegate);
};

constexpr char kBlankUrl[] = "about:blank";
constexpr char kWebPagesOnly[] =
    "La vue sûre s'ouvre uniquement sur une page web (http ou https).";

// « Recharger » en mode lecture : la copie est faite un peu après la fin du
// chargement, car beaucoup de pages se remplissent juste après. Au bout du
// délai maximal, elle est faite même si la page charge encore.
constexpr int64_t kCopyDelayMs = 2'000;
constexpr int64_t kCopyMaxDelayMs = 10'000;

// Une page cachée est fermée après 10 minutes de pause. On lui demande d'abord
// son état, avec 5 secondes pour répondre : au-delà, elle est bloquée.
constexpr int64_t kCloseDelayMs = 10 * 60 * 1'000;
constexpr int64_t kStateDelayMs = 5'000;

// Faux pour une page obtenue en envoyant un formulaire : la recharger
// l'enverrait une deuxième fois.
bool CanReload(CefRefPtr<CefBrowser> browser) {
  CefRefPtr<CefNavigationEntry> entry =
      browser ? browser->GetHost()->GetVisibleNavigationEntry() : nullptr;
  return entry && entry->IsValid() && !entry->HasPostData();
}

}  // namespace

TabManager::TabManager(TabManagerObserver* observer) : observer_(observer) {}

void TabManager::SetClient(CefRefPtr<CefClient> client) {
  client_ = client;
}

void TabManager::SetPagePauser(std::unique_ptr<PagePauser> pauser) {
  pauser_ = std::move(pauser);
}

void TabManager::Shutdown() {
  CEF_REQUIRE_UI_THREAD();
  shut_down_ = true;
  observer_ = nullptr;
  client_ = nullptr;  // Casse le cycle Client <-> TabManager.
  pauser_ = nullptr;
  for (Tab& tab : tabs_) {
    if (tab.safe) {
      tab.safe->Shutdown();  // arrête les moteurs sandboxés
    }
  }
  tabs_.clear();
  lifetime::QuitWhenAllBrowsersClosed();
}

int TabManager::CreateTab(const std::string& url, bool activate) {
  CEF_REQUIRE_UI_THREAD();
  if (shut_down_ || closing_window_) {
    return 0;
  }

  Tab tab;
  tab.id = next_id_++;
  // La page vide n'est pas affichée comme une adresse.
  tab.url = (url == kBlankUrl) ? std::string() : RemoveCredentials(url);

  CefBrowserSettings settings;
  tab.view = CefBrowserView::CreateBrowserView(
      client_, url.empty() ? kBlankUrl : url, settings, nullptr, nullptr,
      new BrowserViewDelegate());
  tab.view->SetVisible(false);

  const std::set<std::string> pages_before =
      pauser_ ? pauser_->ListPages() : std::set<std::string>();
  tabs_.push_back(tab);
  if (observer_) {
    observer_->OnTabCreated(tabs_.back());
  }
  if (pauser_) {
    tabs_.back().page_id = pauser_->FindNewPage(pages_before);
  }
  if (activate || active_id_ == 0) {
    ActivateTab(tab.id);
  } else {
    // Onglet en arrière-plan. Chromium croit visible une page jamais montrée :
    // elle tournerait à plein régime, et sa fenêtre de connexion serait
    // invisible à l'ouverture de l'onglet. On montre donc la vue, à sa taille
    // réelle, puis on la cache aussitôt : rien n'apparaît à l'écran.
    if (CefRefPtr<CefView> parent = tab.view->GetParentView()) {
      tab.view->SetSize(parent->GetSize());
    }
    tab.view->SetVisible(true);
    tab.view->SetVisible(false);
  }
  return tab.id;
}

void TabManager::CloseTab(int tab_id) {
  CEF_REQUIRE_UI_THREAD();
  Tab* tab = FindTab(tab_id);
  if (!tab) {
    return;
  }
  CefRefPtr<CefBrowser> browser = tab->view->GetBrowser();
  if (browser) {
    CancelClose(*tab);  // voir TryCloseAllTabs()
    // Exécute les gestionnaires "beforeunload" de la page, puis DoClose().
    browser->GetHost()->CloseBrowser(false);
  } else {
    // Navigateur pas encore créé : on retire simplement l'onglet.
    RemoveTab(tab_id);
  }
}

void TabManager::CloseActiveTab() {
  CloseTab(active_id_);
}

void TabManager::ActivateTab(int tab_id) {
  CEF_REQUIRE_UI_THREAD();
  Tab* next = FindTab(tab_id);
  if (!next) {
    return;
  }
  Tab* previous = (active_id_ != tab_id) ? FindTab(active_id_) : nullptr;
  if (previous) {
    previous->view->SetVisible(false);
  }
  active_id_ = tab_id;
  // Dans cet ordre : l'observateur cache d'abord la vue sûre. Si la vue normale
  // était déjà visible, le focus passerait au premier champ de la page, qui
  // remonterait jusqu'à lui.
  CefRefPtr<CefBrowserView> view = next->view;
  const bool visible = !next->safe_active;
  if (observer_) {
    observer_->OnActiveTabChanged(previous, *next);
  }
  view->SetVisible(visible);
}

void TabManager::ActivateNextTab(bool forward) {
  CEF_REQUIRE_UI_THREAD();
  if (tabs_.size() < 2) {
    return;
  }
  auto it = std::find_if(tabs_.begin(), tabs_.end(),
                         [this](const Tab& t) { return t.id == active_id_; });
  if (it == tabs_.end()) {
    return;
  }
  const size_t count = tabs_.size();
  const size_t index = static_cast<size_t>(it - tabs_.begin());
  const size_t next = forward ? (index + 1) % count : (index + count - 1) % count;
  ActivateTab(tabs_[next].id);
}

void TabManager::LoadInActiveTab(const std::string& url) {
  CEF_REQUIRE_UI_THREAD();
  Tab* tab = FindTab(active_id_);
  if (!tab) {
    return;
  }
  if (SafeSession* safe = GetActiveSafeSession()) {
    safe->Navigate(url);
    return;
  }
  CefRefPtr<CefBrowser> browser = tab->view->GetBrowser();
  if (browser) {
    browser->GetMainFrame()->LoadURL(url);
    tab->view->RequestFocus();
  }
}

void TabManager::ReloadActiveTab() {
  if (SafeSession* safe = GetActiveSafeSession()) {
    Tab* tab = FindTab(active_id_);
    // Si la vue normale a changé de page entre-temps, plus rien à copier : la
    // page est retéléchargée en mode sûr.
    if (safe->reader_mode() && tab->can_read()) {
      ReloadThenCopy(*tab);
    } else {
      safe->Reload();
    }
    return;
  }
  CefRefPtr<CefBrowser> browser = GetActiveBrowser();
  if (browser) {
    browser->Reload();
  }
}

void TabManager::GoBackInActiveTab() {
  if (SafeSession* safe = GetActiveSafeSession()) {
    safe->GoBack();
    return;
  }
  CefRefPtr<CefBrowser> browser = GetActiveBrowser();
  if (browser && browser->CanGoBack()) {
    browser->GoBack();
  }
}

void TabManager::GoForwardInActiveTab() {
  if (SafeSession* safe = GetActiveSafeSession()) {
    safe->GoForward();
    return;
  }
  CefRefPtr<CefBrowser> browser = GetActiveBrowser();
  if (browser && browser->CanGoForward()) {
    browser->GoForward();
  }
}

std::string TabManager::ToggleSafeView() {
  CEF_REQUIRE_UI_THREAD();
  Tab* tab = FindTab(active_id_);
  if (!tab) {
    return "Aucun onglet";
  }
  if (!tab->safe_active) {
    return OpenReaderView();
  }
  // Retour à la vue normale.
  tab->safe_active = false;
  UpdatePause(*tab);
  SyncPage(*tab);
  if (CefRefPtr<CefBrowser> browser = tab->view->GetBrowser()) {
    browser->GetHost()->SetAudioMuted(false);
  }
  // Même ordre que dans ActivateTab().
  CefRefPtr<CefBrowserView> view = tab->view;
  if (observer_) {
    observer_->OnViewSwitched(*tab);
  }
  view->SetVisible(true);
  return std::string();
}

std::string TabManager::OpenReaderView() {
  CEF_REQUIRE_UI_THREAD();
  Tab* tab = FindTab(active_id_);
  if (!tab) {
    return "Aucun onglet";
  }
  if (!IsAllowedWebUrl(tab->url)) {
    return kWebPagesOnly;
  }
  if (!tab->safe_active || !tab->safe->reader_mode()) {
    // SECURITY: page ouverte seulement en mode sûr (lien suivi) : la copier
    // obligerait à lancer d'abord ses scripts dans la vue normale.
    if (tab->safe_active && !tab->can_read()) {
      return "Cette page n'est pas ouverte dans la vue normale : rien à copier.";
    }
    EnsureSafeSession(*tab);
    if (tab->life == PageLife::kOpen) {
      RequestSnapshot(*tab);
    } else {
      ReloadThenCopy(*tab);
    }
  }
  ShowSafeView(*tab);
  return std::string();
}

std::string TabManager::OpenSafeView() {
  CEF_REQUIRE_UI_THREAD();
  Tab* tab = FindTab(active_id_);
  if (!tab) {
    return "Aucun onglet";
  }
  const std::string url = tab->shown_url();
  if (!IsAllowedWebUrl(url)) {
    return kWebPagesOnly;
  }
  // La page est retéléchargée même si la vue sûre en a une copie (lecture).
  SafeSession* safe = EnsureSafeSession(*tab);
  if (safe->url() != url || safe->reader_mode()) {
    safe->Navigate(url);
  }
  ShowSafeView(*tab);
  return std::string();
}

// Affiche la vue sûre de l'onglet actif à la place de sa vue normale, dont la
// page est mise en pause.
void TabManager::ShowSafeView(Tab& tab) {
  tab.safe_active = true;
  tab.view->SetVisible(false);
  if (CefRefPtr<CefBrowser> browser = tab.view->GetBrowser()) {
    // Aucun son non plus pendant que la page se recharge (ReloadThenCopy()).
    browser->GetHost()->SetAudioMuted(true);
  }
  UpdatePause(tab);
  if (observer_) {
    observer_->OnViewSwitched(tab);
  }
}

// Crée la vue sûre de l'onglet si besoin, à la taille actuelle.
SafeSession* TabManager::EnsureSafeSession(Tab& tab) {
  if (!tab.safe) {
    tab.safe = new SafeSession(tab.id, this);
  }
  if (safe_width_ > 0 && safe_height_ > 0) {
    tab.safe->SetViewport(safe_width_, safe_height_, safe_scale_);
  }
  return tab.safe.get();
}

// Mode lecture : demande une copie de la page de la vue normale (même en
// pause). La réponse arrive dans OnSnapshotReceived().
void TabManager::RequestSnapshot(Tab& tab) {
  const int id = tab.safe->BeginSnapshot(tab.url, false);
  if (CefRefPtr<CefBrowser> browser = tab.view->GetBrowser()) {
    RequestDomSnapshot(browser->GetMainFrame(), id);
  }
  if (tab.paused) {
    StartCloseTimer(tab);  // ne pas fermer la page avant sa réponse
  }
}

// « Recharger » en mode lecture : la page de la vue normale est relancée,
// rechargée, copiée, puis remise en pause.
void TabManager::ReloadThenCopy(Tab& tab) {
  CefRefPtr<CefBrowser> browser = tab.view->GetBrowser();
  if (!CanReload(browser)) {
    RequestSnapshot(tab);  // on refait seulement la copie
    return;
  }
  const int id = tab.safe->BeginSnapshot(tab.url, true);
  tab.copy_after_load = id;
  UpdatePause(tab);
  browser->Reload();
  CefPostDelayedTask(TID_UI,
                     base::BindOnce(&TabManager::CopyReloadedPage,
                                    CefRefPtr<TabManager>(this), tab.id, id, true),
                     kCopyMaxDelayMs);
}

void TabManager::OnLoadingChanged(CefRefPtr<CefBrowser> browser, bool loading) {
  Tab* tab = FindTabByBrowser(browser);
  if (tab && !loading && tab->copy_after_load != 0) {
    CefPostDelayedTask(TID_UI,
                       base::BindOnce(&TabManager::CopyReloadedPage,
                                      CefRefPtr<TabManager>(this), tab->id,
                                      tab->copy_after_load, false),
                       kCopyDelayMs);
  }
}

void TabManager::CopyReloadedPage(int tab_id, int copy_id, bool even_if_loading) {
  Tab* tab = FindTab(tab_id);
  if (!tab || tab->copy_after_load != copy_id || !tab->safe->IsWaitingForSnapshot(copy_id)) {
    return;  // copie déjà demandée, ou abandonnée par l'utilisateur
  }
  CefRefPtr<CefBrowser> browser = tab->view->GetBrowser();
  if (!browser || (browser->IsLoading() && !even_if_loading)) {
    return;  // la page charge de nouveau : on reviendra à la fin
  }
  tab->copy_after_load = 0;
  RequestDomSnapshot(browser->GetMainFrame(), copy_id);
  UpdatePause(*tab);
}

// La vue normale va resservir. Si l'utilisateur a changé de page en vue sûre,
// elle charge cette page. Si sa page a été fermée, elle la recharge.
void TabManager::SyncPage(Tab& tab) {
  CefRefPtr<CefBrowser> browser = tab.view->GetBrowser();
  if (!browser || tab.life == PageLife::kClosing) {
    return;  // tout serait perdu avec le processus : voir OnPageGone()
  }
  const std::string safe_url = tab.safe ? tab.safe->url() : std::string();
  if (!safe_url.empty() && safe_url != tab.url && IsAllowedWebUrl(safe_url)) {
    tab.closed_state = PageState();  // autre page : elle s'ouvre en haut
    browser->GetMainFrame()->LoadURL(safe_url);
  } else if (tab.life == PageLife::kClosed) {
    browser->Reload();
  }
}

// La page de la vue normale est en pause tant que la vue sûre est affichée,
// sauf pendant qu'on la recharge pour la copier.
void TabManager::UpdatePause(Tab& tab) {
  const bool reloading = tab.safe && tab.safe->IsWaitingForSnapshot(tab.copy_after_load);
  const bool pause = tab.safe_active && !reloading;
  if (pause != tab.paused && pauser_) {
    tab.paused = pause;
    pauser_->SetPaused(tab.page_id, pause);
    if (pause) {
      StartCloseTimer(tab);
    } else {
      CancelClose(tab);
    }
  }
}

// Page en pause : fermée dans 10 minutes, sauf si CancelClose() est appelée
// d'ici là. Le compte à rebours précédent est oublié.
void TabManager::StartCloseTimer(Tab& tab) {
  CefPostDelayedTask(TID_UI,
                     base::BindOnce(&TabManager::PrepareClose,
                                    CefRefPtr<TabManager>(this), tab.id, ++tab.close_id),
                     kCloseDelayMs);
}

void TabManager::CancelClose(Tab& tab) {
  ++tab.close_id;
}

void TabManager::PrepareClose(int tab_id, int close_id) {
  Tab* tab = FindTab(tab_id);
  if (!tab || tab->close_id != close_id) {
    return;
  }
  // La page sera rechargée au retour : on garde celles où cela ferait perdre
  // ce que l'utilisateur a écrit ou envoyé.
  CefRefPtr<CefBrowser> browser = tab->view->GetBrowser();
  if (tab->life != PageLife::kOpen || tab->typed || !CanReload(browser)) {
    return;
  }
  RequestPageState(browser, close_id);
  CefPostDelayedTask(TID_UI,
                     base::BindOnce(&TabManager::CloseHiddenPage,
                                    CefRefPtr<TabManager>(this), tab_id, close_id),
                     kStateDelayMs);
}

void TabManager::OnPageStateReceived(CefRefPtr<CefBrowser> browser,
                                     bool main_frame,
                                     const PageState& state) {
  Tab* tab = FindTabByBrowser(browser);
  if (!tab || tab->close_id != state.id) {
    return;
  }
  if (state.filled_in) {
    CancelClose(*tab);  // l'utilisateur perdrait ce qu'il a rempli
  } else if (main_frame) {
    tab->closed_state = state;
  }
}

void TabManager::CloseHiddenPage(int tab_id, int close_id) {
  Tab* tab = FindTab(tab_id);
  if (!tab || tab->close_id != close_id) {
    return;
  }
  std::vector<CefRefPtr<CefBrowser>> other_tabs;
  for (const Tab& other : tabs_) {
    CefRefPtr<CefBrowser> browser = other.view->GetBrowser();
    if (other.id != tab_id && browser) {
      other_tabs.push_back(browser);
    }
  }
  if (!ClosePage(tab->view->GetBrowser(), other_tabs)) {
    StartCloseTimer(*tab);  // un autre onglet en a besoin : on réessaiera
    return;
  }
  tab->life = PageLife::kClosing;
}

void TabManager::OnPageGone(CefRefPtr<CefBrowser> browser) {
  Tab* tab = FindTabByBrowser(browser);
  if (!tab) {
    return;
  }
  const bool crashed = tab->life != PageLife::kClosing;
  tab->life = PageLife::kClosed;
  if (crashed) {
    CancelClose(*tab);
    tab->closed_state = PageState();  // position inconnue
  } else if (!tab->paused) {
    SyncPage(*tab);  // l'utilisateur est revenu pendant la fermeture
  }
}

void TabManager::OnUserTyped(CefRefPtr<CefBrowser> browser) {
  if (Tab* tab = FindTabByBrowser(browser)) {
    tab->typed = true;
    tab->typed_before = true;
  }
}

void TabManager::OnDocumentStarted(CefRefPtr<CefBrowser> browser,
                                   CefRefPtr<CefFrame> frame,
                                   bool from_history) {
  Tab* tab = FindTabByBrowser(browser);
  if (!tab) {
    return;
  }
  if (frame->IsMain()) {
    // Chromium remet le texte tapé dans une page précédente ou suivante.
    tab->typed = from_history && tab->typed_before;
    if (tab->life == PageLife::kClosed) {
      RestoreScroll(frame, tab->closed_state);
    }
    tab->life = PageLife::kOpen;
    tab->closed_state = PageState();
  }
  if (tab->paused) {
    // Page ou cadre demandé avant la pause, et arrivé après. On attend que
    // Chromium ait fini de l'installer.
    CefPostTask(TID_UI, base::BindOnce(&TabManager::PauseNewDocument,
                                       CefRefPtr<TabManager>(this), tab->id));
  }
}

void TabManager::PauseNewDocument(int tab_id) {
  Tab* tab = FindTab(tab_id);
  if (tab && tab->paused && pauser_) {
    pauser_->SetPaused(tab->page_id, true);
  }
}

void TabManager::OnSnapshotReceived(CefRefPtr<CefBrowser> browser,
                                    const std::string& url,
                                    const DomSnapshot& snapshot) {
  Tab* tab = FindTabByBrowser(browser);
  if (tab && tab->safe) {
    // Vérifie que cette copie est attendue.
    tab->safe->OnSnapshotDone(RemoveCredentials(url), snapshot);
  }
}

void TabManager::SetSafeViewport(int width, int height, int scale) {
  CEF_REQUIRE_UI_THREAD();
  safe_width_ = width;
  safe_height_ = height;
  safe_scale_ = scale;
  if (SafeSession* safe = GetActiveSafeSession()) {
    safe->SetViewport(width, height, scale);
  }
}

SafeSession* TabManager::GetActiveSafeSession() {
  Tab* tab = FindTab(active_id_);
  return (tab && tab->safe_active) ? tab->safe.get() : nullptr;
}

void TabManager::OnSafeSessionChanged(int tab_id) {
  Tab* tab = FindTab(tab_id);
  if (!tab) {
    return;
  }
  UpdatePause(*tab);  // la copie n'est peut-être plus attendue
  if (observer_) {
    observer_->OnTabUpdated(*tab);
  }
}

void TabManager::OnSafeFrameReady(int tab_id) {
  Tab* tab = FindTab(tab_id);
  if (tab && observer_) {
    observer_->OnSafeFrameReady(*tab);
  }
}

CefRefPtr<CefBrowser> TabManager::GetActiveBrowser() {
  CEF_REQUIRE_UI_THREAD();
  Tab* tab = FindTab(active_id_);
  return tab ? tab->view->GetBrowser() : nullptr;
}

bool TabManager::TryCloseAllTabs() {
  CEF_REQUIRE_UI_THREAD();
  closing_window_ = true;
  bool all_ready = true;
  for (Tab& tab : tabs_) {
    // Une question « Quitter le site ? » peut s'afficher. Sa page ne doit plus
    // être fermée : l'onglet se fermerait sans attendre la réponse.
    CancelClose(tab);
    CefRefPtr<CefBrowser> browser = tab.view->GetBrowser();
    if (browser && !browser->GetHost()->TryCloseBrowser()) {
      all_ready = false;
    }
  }
  return all_ready;
}

const Tab* TabManager::GetActiveTab() const {
  for (const Tab& tab : tabs_) {
    if (tab.id == active_id_) {
      return &tab;
    }
  }
  return nullptr;
}

void TabManager::OnBrowserCreated(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  CefRefPtr<CefBrowserView> view = CefBrowserView::GetForBrowser(browser);
  if (!view) {
    return;
  }
  for (Tab& tab : tabs_) {
    if (tab.view->IsSame(view)) {
      tab.browser_id = browser->GetIdentifier();
      return;
    }
  }
}

void TabManager::OnAddressChanged(CefRefPtr<CefBrowser> browser,
                                  const std::string& url) {
  Tab* tab = FindTabByBrowser(browser);
  if (!tab) {
    return;
  }
  tab->url = (url == kBlankUrl) ? std::string() : RemoveCredentials(url);
  if (observer_) {
    observer_->OnTabUpdated(*tab);
  }
}

void TabManager::OnTitleChanged(CefRefPtr<CefBrowser> browser,
                                const std::string& title) {
  Tab* tab = FindTabByBrowser(browser);
  if (!tab) {
    return;
  }
  // Tant que la page n'a pas de titre, Chromium renvoie l'adresse.
  tab->title = (title == kBlankUrl) ? std::string() : RemoveCredentials(title);
  if (observer_) {
    observer_->OnTabUpdated(*tab);
  }
}

bool TabManager::OnDoClose(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  if (closing_window_ || shut_down_) {
    // Fermeture de toute la fenêtre : comportement standard de CEF
    // (la fenêtre redemande CanClose(), puis se ferme avec ses vues).
    return false;
  }
  // Fermeture d'un seul onglet : on retire sa vue nous-mêmes. Retourner
  // false ici ferait fermer toute la fenêtre.
  Tab* tab = FindTabByBrowser(browser);
  if (tab) {
    RemoveTab(tab->id);
  }
  return true;
}

void TabManager::OnBrowserClosed(CefRefPtr<CefBrowser> browser) {
  CEF_REQUIRE_UI_THREAD();
  // Fermeture d'un onglet : il a déjà été retiré dans OnDoClose().
  // Fermeture de la fenêtre : la fenêtre détruit elle-même ses vues, on
  // oublie juste l'onglet, sans toucher à l'affichage.
  const int browser_id = browser->GetIdentifier();
  for (Tab& tab : tabs_) {
    if (tab.browser_id == browser_id && tab.safe) {
      tab.safe->Shutdown();
    }
  }
  tabs_.erase(std::remove_if(tabs_.begin(), tabs_.end(),
                             [browser_id](const Tab& t) {
                               return t.browser_id == browser_id;
                             }),
              tabs_.end());
}

Tab* TabManager::FindTab(int tab_id) {
  for (Tab& tab : tabs_) {
    if (tab.id == tab_id) {
      return &tab;
    }
  }
  return nullptr;
}

Tab* TabManager::FindTabByBrowser(CefRefPtr<CefBrowser> browser) {
  const int browser_id = browser->GetIdentifier();
  for (Tab& tab : tabs_) {
    if (tab.browser_id == browser_id) {
      return &tab;
    }
  }
  return nullptr;
}

void TabManager::RemoveTab(int tab_id) {
  auto it = std::find_if(tabs_.begin(), tabs_.end(),
                         [tab_id](const Tab& t) { return t.id == tab_id; });
  if (it == tabs_.end()) {
    return;
  }
  // On garde une copie : la vue doit rester vivante le temps de la retirer.
  const Tab removed = *it;
  const size_t index = static_cast<size_t>(it - tabs_.begin());
  tabs_.erase(it);
  if (removed.safe) {
    removed.safe->Shutdown();  // arrête le moteur sandboxé de l'onglet
  }

  if (observer_) {
    observer_->OnTabRemoved(removed);
  }

  if (tabs_.empty()) {
    active_id_ = 0;
    if (observer_) {
      observer_->OnAllTabsClosed();
    }
    return;
  }
  if (removed.id == active_id_) {
    // On active l'onglet voisin (celui de droite, sinon celui de gauche).
    active_id_ = 0;
    ActivateTab(tabs_[std::min(index, tabs_.size() - 1)].id);
  }
}

}  // namespace gotthard
