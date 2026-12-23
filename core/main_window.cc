#include "core/main_window.h"

#include <windows.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

#include "include/views/cef_box_layout.h"
#include "include/views/cef_browser_view.h"
#include "include/views/cef_browser_view_delegate.h"
#include "include/views/cef_fill_layout.h"
#include "include/views/cef_overlay_controller.h"
#include "include/views/cef_panel.h"
#include "include/views/cef_window.h"
#include "include/views/cef_window_delegate.h"
#include "include/wrapper/cef_helpers.h"

#include "core/client.h"
#include "core/page_pauser.h"
#include "core/tab_manager.h"
#include "core/ui_bridge.h"
#include "core/ui_client.h"
#include "core/ui_resources.h"

namespace gotthard {

namespace {

constexpr char kAppName[] = "gotthard";
constexpr int kDefaultWidth = 1280;
constexpr int kDefaultHeight = 800;
constexpr int kToolbarHeight = 76;   // Onglets (34) + adresse (41) + bordure.
constexpr int kPaletteWidth = 640;
constexpr int kPaletteHeight = 380;
constexpr int kPaletteMargin = 24;

// Commandes des raccourcis clavier.
enum Command {
  kCommandNewTab = 1,
  kCommandCloseTab,
  kCommandNextTab,
  kCommandPreviousTab,
  kCommandPalette,
  kCommandFocusAddress,
  kCommandToggleSafe,
};

const char* SafeStatusName(SafeStatus status) {
  switch (status) {
    case SafeStatus::kLoading:
      return "loading";
    case SafeStatus::kReady:
      return "ready";
    case SafeStatus::kError:
      return "error";
    case SafeStatus::kIdle:
      break;
  }
  return "idle";
}

// Vue d'une page de l'interface : taille fixe, style Alloy (sans interface
// Chrome).
class UiViewDelegate : public CefBrowserViewDelegate {
 public:
  explicit UiViewDelegate(const CefSize& size) : size_(size) {}

  CefSize GetPreferredSize(CefRefPtr<CefView> view) override { return size_; }

  cef_runtime_style_t GetBrowserRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }

 private:
  CefSize size_;

  IMPLEMENT_REFCOUNTING(UiViewDelegate);
};

CefRefPtr<CefBrowserView> CreateUiView(CefRefPtr<CefClient> client,
                                       const char* url,
                                       const CefSize& size) {
  CefBrowserSettings settings;
  return CefBrowserView::CreateBrowserView(client, url, settings, nullptr,
                                           nullptr, new UiViewDelegate(size));
}

// Fenêtre : place les vues, gère les raccourcis, suit les onglets et exécute
// les actions demandées par l'interface.
class WindowDelegate : public CefWindowDelegate,
                       public TabManagerObserver,
                       public UiBridgeDelegate {
 public:
  explicit WindowDelegate(const std::string& start_url)
      : start_url_(start_url) {}

  // --- CefWindowDelegate ---

  void OnWindowCreated(CefRefPtr<CefWindow> window) override {
    window_ = window;
    tab_manager_ = new TabManager(this);
    tab_manager_->SetClient(new Client(tab_manager_));
    ui_client_ = new UiClient(tab_manager_, this);

    // Disposition verticale : barre du haut (hauteur fixe), puis la page qui
    // prend toute la place restante (flex à 1).
    CefBoxLayoutSettings layout_settings;
    layout_settings.horizontal = false;
    CefRefPtr<CefBoxLayout> layout = window->SetToBoxLayout(layout_settings);

    // Attention : une taille avec une dimension à 0 est considérée « vide » et
    // ignorée par Views. La largeur est de toute façon étirée par la
    // disposition.
    toolbar_ = CreateUiView(ui_client_, kToolbarUrl,
                            CefSize(kDefaultWidth, kToolbarHeight));
    window->AddChildView(toolbar_);

    // Zone des pages : toutes les vues Blink sont empilées ici, seule celle
    // de l'onglet actif est visible.
    content_ = CefPanel::CreatePanel(nullptr);
    content_->SetToFillLayout();
    window->AddChildView(content_);
    layout->SetFlexForView(content_, 1);

    // Vue sûre : une seule page gotthard://ui/safe.html pour la fenêtre, qui
    // affiche l'image de l'onglet actif quand il est en vue sûre. Chaque
    // onglet a son propre moteur (processus sandboxé) dans sa SafeSession.
    safe_view_ = CreateUiView(ui_client_, kSafeUrl,
                              CefSize(kDefaultWidth, kDefaultHeight));
    content_->AddChildView(safe_view_);
    safe_view_->SetVisible(false);

    // Palette : ajoutée en dernier pour être au-dessus de tout le reste.
    palette_ = CreateUiView(ui_client_, kPaletteUrl,
                            CefSize(kPaletteWidth, kPaletteHeight));
    palette_overlay_ =
        window->AddOverlayView(palette_, CEF_DOCKING_MODE_CUSTOM, true);

    // SECURITY: raccourcis en haute priorité : la page ne les reçoit pas et
    // ne peut donc pas les bloquer (ex. empêcher la fermeture d'un onglet).
    window->SetAccelerator(kCommandNewTab, 'T', false, true, false, true);
    window->SetAccelerator(kCommandCloseTab, 'W', false, true, false, true);
    window->SetAccelerator(kCommandNextTab, VK_TAB, false, true, false, true);
    window->SetAccelerator(kCommandPreviousTab, VK_TAB, true, true, false, true);
    window->SetAccelerator(kCommandPalette, 'K', false, true, false, true);
    window->SetAccelerator(kCommandFocusAddress, 'L', false, true, false, true);
    window->SetAccelerator(kCommandToggleSafe, 'S', true, true, false, true);

    window->SetTitle(kAppName);
    window->CenterWindow(CefSize(kDefaultWidth, kDefaultHeight));
    window->Show();

    if (CefRefPtr<CefBrowser> toolbar = toolbar_->GetBrowser()) {
      tab_manager_->SetPagePauser(std::make_unique<PagePauser>(toolbar));
    }
    tab_manager_->CreateTab(start_url_, true);
  }

  void OnWindowDestroyed(CefRefPtr<CefWindow> window) override {
    ui_client_->bridge()->Shutdown();
    tab_manager_->Shutdown();
    SetSafeFrame(nullptr);
    safe_view_ = nullptr;
    tab_manager_ = nullptr;
    ui_client_ = nullptr;
    palette_overlay_ = nullptr;
    palette_ = nullptr;
    toolbar_ = nullptr;
    content_ = nullptr;
    window_ = nullptr;
  }

  bool CanClose(CefRefPtr<CefWindow> window) override {
    // On laisse chaque onglet se fermer proprement (événements
    // "beforeunload" des pages). Les vues de l'interface n'en ont pas
    // besoin : elles sont détruites avec la fenêtre (cas prévu par CEF).
    return tab_manager_->TryCloseAllTabs();
  }

  bool OnAccelerator(CefRefPtr<CefWindow> window, int command_id) override {
    switch (command_id) {
      case kCommandNewTab:
        tab_manager_->CreateTab(std::string(), true);
        return true;
      case kCommandCloseTab:
        tab_manager_->CloseActiveTab();
        return true;
      case kCommandNextTab:
        tab_manager_->ActivateNextTab(true);
        return true;
      case kCommandPreviousTab:
        tab_manager_->ActivateNextTab(false);
        return true;
      case kCommandPalette:
        TogglePalette();
        return true;
      case kCommandFocusAddress:
        HidePalette();
        FocusAddressBar();
        return true;
      case kCommandToggleSafe:
        HidePalette();
        if (!tab_manager_->ToggleSafeView().empty()) {
          FocusActiveTab();
        }
        return true;
      default:
        return false;
    }
  }

  void OnLayoutChanged(CefRefPtr<CefView> view, const CefRect& new_bounds) override {
    if (palette_overlay_ && palette_overlay_->IsVisible()) {
      PositionPalette();
    }
  }

  cef_runtime_style_t GetWindowRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }

  // --- TabManagerObserver ---

  void OnTabCreated(const Tab& tab) override {
    content_->AddChildView(tab.view);
    ui_client_->bridge()->BroadcastState();
  }

  void OnTabRemoved(const Tab& tab) override {
    content_->RemoveChildView(tab.view);
    ui_client_->bridge()->BroadcastState();
  }

  void OnTabUpdated(const Tab& tab) override {
    ui_client_->bridge()->BroadcastState();
    if (tab.id == tab_manager_->active_tab_id()) {
      UpdateTitle(tab);
      if (tab.safe_active && tab.safe) {
        ui_client_->bridge()->SendSafeStatus(SafeStatusName(tab.safe->status()),
                                             tab.safe->message());
        if (!tab.safe->frame()) {
          ShowSafeFrame(nullptr);  // L'adresse a changé : cache l'ancienne page.
        }
      }
    }
  }

  void OnActiveTabChanged(const Tab* previous, const Tab& active) override {
    ShowViewOf(active);
    ui_client_->bridge()->BroadcastState();
    UpdateTitle(active);
    FocusActiveTab();
  }

  void OnViewSwitched(const Tab& tab) override {
    if (tab.id != tab_manager_->active_tab_id()) {
      return;
    }
    ShowViewOf(tab);
    ui_client_->bridge()->BroadcastState();
    UpdateTitle(tab);
    FocusActiveTab();
  }

  void OnSafeFrameReady(const Tab& tab) override {
    if (tab.id == tab_manager_->active_tab_id() && tab.safe_active && tab.safe) {
      ShowSafeFrame(tab.safe->frame());
    }
  }

  void OnAllTabsClosed() override { window_->Close(); }

  // --- UiBridgeDelegate ---

  void HidePalette() override {
    if (palette_overlay_ && palette_overlay_->IsVisible()) {
      palette_overlay_->SetVisible(false);
    }
  }

  void FocusAddressBar() override {
    toolbar_->RequestFocus();
    ui_client_->bridge()->SendEvent(UiBridge::Page::kToolbar, "focus_address");
  }

  void FocusActiveTab() override {
    const Tab* active = tab_manager_->GetActiveTab();
    if (!active) {
      return;
    }
    // Nouvel onglet : on tape directement l'adresse. Sinon : la page.
    if (active->shown_url().empty()) {
      FocusAddressBar();
    } else if (active->safe_active) {
      safe_view_->RequestFocus();
    } else {
      active->view->RequestFocus();
    }
  }

  void CloseWindow() override { window_->Close(); }

  void OnSafePageReady() override {
    if (const Tab* active = tab_manager_->GetActiveTab()) {
      ShowViewOf(*active);
    }
  }

 private:
  void TogglePalette() {
    if (palette_overlay_->IsVisible()) {
      HidePalette();
      FocusActiveTab();
      return;
    }
    PositionPalette();
    palette_overlay_->SetVisible(true);
    palette_->RequestFocus();
    ui_client_->bridge()->SendEvent(UiBridge::Page::kPalette, "palette_open");
  }

  // Centre la palette horizontalement, en haut de la zone des pages.
  void PositionPalette() {
    const CefRect area = content_->GetBounds();
    const int width = std::min(kPaletteWidth, area.width - 2 * kPaletteMargin);
    const int height = std::min(kPaletteHeight, area.height - 2 * kPaletteMargin);
    if (width <= 0 || height <= 0) {
      return;
    }
    palette_overlay_->SetBounds(CefRect(area.x + (area.width - width) / 2,
                                        area.y + kPaletteMargin, width, height));
  }

  void UpdateTitle(const Tab& tab) {
    // Le titre vient de la page web : il n'est affiché que comme texte brut
    // dans la barre de titre native, jamais interprété.
    const std::string& title = tab.shown_title();
    window_->SetTitle(title.empty() ? std::string(kAppName)
                                    : title + " - " + kAppName);
  }

  // Affiche la vue sûre si l'onglet est en vue sûre (avec son image et son
  // état), sinon la cache. La vue Blink est gérée par le TabManager.
  void ShowViewOf(const Tab& tab) {
    const bool safe = tab.safe_active && tab.safe;
    safe_view_->SetVisible(safe);
    if (!safe) {
      ShowSafeFrame(nullptr);
      return;
    }
    ui_client_->bridge()->SendSafeStatus(SafeStatusName(tab.safe->status()),
                                         tab.safe->message());
    ShowSafeFrame(tab.safe->frame());
  }

  // Montre cette image dans la vue sûre, ou aucune (nullptr).
  void ShowSafeFrame(std::shared_ptr<const std::string> frame) {
    ui_client_->bridge()->SendSafeFrame(SetSafeFrame(std::move(frame)));
  }

  std::string start_url_;
  CefRefPtr<CefWindow> window_;
  CefRefPtr<TabManager> tab_manager_;
  CefRefPtr<UiClient> ui_client_;
  CefRefPtr<CefBrowserView> toolbar_;
  CefRefPtr<CefPanel> content_;
  CefRefPtr<CefBrowserView> palette_;
  CefRefPtr<CefOverlayController> palette_overlay_;
  CefRefPtr<CefBrowserView> safe_view_;

  IMPLEMENT_REFCOUNTING(WindowDelegate);
};

}  // namespace

// static
void MainWindow::Create(const std::string& start_url) {
  CEF_REQUIRE_UI_THREAD();
  CefWindow::CreateTopLevelWindow(new WindowDelegate(start_url));
}

}  // namespace gotthard
