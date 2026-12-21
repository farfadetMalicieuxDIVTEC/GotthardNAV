#include "core/tab_manager.h"

#include <algorithm>

#include "include/views/cef_browser_view_delegate.h"
#include "include/wrapper/cef_helpers.h"

#include "core/lifetime.h"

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
  tab.url = (url == kBlankUrl) ? std::string() : url;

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
  next->view->SetVisible(true);
  if (observer_) {
    observer_->OnActiveTabChanged(previous, *next);
  }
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
  CefRefPtr<CefBrowser> browser = tab->view->GetBrowser();
  if (browser) {
    browser->GetMainFrame()->LoadURL(url);
    tab->view->RequestFocus();
  }
}

void TabManager::ReloadActiveTab() {
  CefRefPtr<CefBrowser> browser = GetActiveBrowser();
  if (browser) {
    browser->Reload();
  }
}

void TabManager::GoBackInActiveTab() {
  CefRefPtr<CefBrowser> browser = GetActiveBrowser();
  if (browser && browser->CanGoBack()) {
    browser->GoBack();
  }
}

void TabManager::GoForwardInActiveTab() {
  CefRefPtr<CefBrowser> browser = GetActiveBrowser();
  if (browser && browser->CanGoForward()) {
    browser->GoForward();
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
  tab->url = (url == kBlankUrl) ? std::string() : url;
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
  tab->title = (title == kBlankUrl) ? std::string() : title;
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
