#include "core/tab_manager.h"

#include <algorithm>

#include "include/views/cef_browser_view_delegate.h"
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

}  // namespace

TabManager::TabManager(TabManagerObserver* observer) : observer_(observer) {}

void TabManager::SetClient(CefRefPtr<CefClient> client) {
  client_ = client;
}

void TabManager::Shutdown() {
  CEF_REQUIRE_UI_THREAD();
  shut_down_ = true;
  observer_ = nullptr;
  client_ = nullptr;  // Casse le cycle Client <-> TabManager.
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

  tabs_.push_back(tab);
  if (observer_) {
    observer_->OnTabCreated(tabs_.back());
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
    if (safe->reader_mode() && safe->url() == tab->url) {
      RequestSnapshot(*tab);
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
  // Retour à la vue normale. Si l'utilisateur a changé de page en vue sûre, la
  // vue normale charge cette page.
  tab->safe_active = false;
  const std::string safe_url = tab->safe ? tab->safe->url() : std::string();
  CefRefPtr<CefBrowser> browser = tab->view->GetBrowser();
  if (browser && !safe_url.empty() && safe_url != tab->url && IsAllowedWebUrl(safe_url)) {
    browser->GetMainFrame()->LoadURL(safe_url);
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
    RequestSnapshot(*tab);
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

// Affiche la vue sûre de l'onglet actif à la place de sa vue normale.
void TabManager::ShowSafeView(Tab& tab) {
  tab.safe_active = true;
  tab.view->SetVisible(false);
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

// Mode lecture : demande une copie de la page de la vue normale. La réponse
// arrive dans OnSnapshotReceived().
void TabManager::RequestSnapshot(Tab& tab) {
  const int id = tab.safe->BeginSnapshot(tab.url);
  if (CefRefPtr<CefBrowser> browser = tab.view->GetBrowser()) {
    RequestDomSnapshot(browser->GetMainFrame(), id);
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
  if (tab && observer_) {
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
  for (const Tab& tab : tabs_) {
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
