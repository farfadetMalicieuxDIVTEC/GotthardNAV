#include "core/main_window.h"

#include <windows.h>

#include <optional>

#include "include/views/cef_box_layout.h"
#include "include/views/cef_fill_layout.h"
#include "include/views/cef_panel.h"
#include "include/views/cef_textfield_delegate.h"
#include "include/views/cef_window.h"
#include "include/views/cef_window_delegate.h"
#include "include/wrapper/cef_helpers.h"

#include "core/client.h"
#include "core/tab_manager.h"
#include "core/tab_strip.h"
#include "core/url_input.h"

namespace gotthard {

namespace {

constexpr char kAppName[] = "gotthard";
constexpr char kAddressPlaceholder[] = "Saisir une adresse";
constexpr char kAddressRefused[] =
    "Adresse refusée : seules les adresses http et https sont autorisées";
constexpr int kDefaultWidth = 1280;
constexpr int kDefaultHeight = 800;

// Commandes des raccourcis clavier.
enum Command {
  kCommandNewTab = 1,
  kCommandCloseTab,
  kCommandNextTab,
  kCommandPreviousTab,
};

// Barre d'adresse : charge l'adresse tapée dans l'onglet actif (Entrée).
class AddressBarDelegate : public CefTextfieldDelegate {
 public:
  explicit AddressBarDelegate(CefRefPtr<TabManager> tab_manager)
      : tab_manager_(tab_manager) {}

  bool OnKeyboardEvent(CefRefPtr<CefTextfield> textfield,
                       const CefKeyboardInputEvent& event) override {
    if (event.type != CEF_KEY_EVENT_RAWKEYDOWN ||
        event.windows_key_code != VK_RETURN) {
      return false;  // Les autres touches gardent leur comportement normal.
    }

    std::optional<std::string> url =
        NormalizeAddressInput(textfield->GetText().ToString());
    if (!url) {
      // On vide le champ pour afficher le message d'erreur à la place.
      SetTextfieldText(textfield, "");
      textfield->SetPlaceholderText(kAddressRefused);
      return true;
    }

    textfield->SetPlaceholderText(kAddressPlaceholder);
    tab_manager_->LoadInActiveTab(*url);
    return true;
  }

 private:
  CefRefPtr<TabManager> tab_manager_;

  IMPLEMENT_REFCOUNTING(AddressBarDelegate);
};

// Fenêtre : place les vues, gère les raccourcis, et suit les onglets.
class WindowDelegate : public CefWindowDelegate, public TabManagerObserver {
 public:
  explicit WindowDelegate(const std::string& start_url)
      : start_url_(start_url) {}

  // --- CefWindowDelegate ---

  void OnWindowCreated(CefRefPtr<CefWindow> window) override {
    window_ = window;
    tab_manager_ = new TabManager(this);
    tab_manager_->SetClient(new Client(tab_manager_));

    // Disposition verticale : onglets, adresse (hauteur fixe), puis la page
    // qui prend toute la place restante (flex à 1).
    CefBoxLayoutSettings layout_settings;
    layout_settings.horizontal = false;
    CefRefPtr<CefBoxLayout> layout = window->SetToBoxLayout(layout_settings);

    tab_strip_ = TabStrip::Create(tab_manager_);
    window->AddChildView(tab_strip_);

    address_bar_ =
        CefTextfield::CreateTextfield(new AddressBarDelegate(tab_manager_));
    address_bar_->SetPlaceholderText(kAddressPlaceholder);
    window->AddChildView(address_bar_);

    // Zone des pages : toutes les vues Blink sont empilées ici, seule celle
    // de l'onglet actif est visible.
    content_ = CefPanel::CreatePanel(nullptr);
    content_->SetToFillLayout();
    window->AddChildView(content_);
    layout->SetFlexForView(content_, 1);

    // SECURITY: raccourcis en haute priorité : la page ne les reçoit pas et
    // ne peut donc pas les bloquer (ex. empêcher la fermeture d'un onglet).
    window->SetAccelerator(kCommandNewTab, 'T', false, true, false, true);
    window->SetAccelerator(kCommandCloseTab, 'W', false, true, false, true);
    window->SetAccelerator(kCommandNextTab, VK_TAB, false, true, false, true);
    window->SetAccelerator(kCommandPreviousTab, VK_TAB, true, true, false, true);

    window->SetTitle(kAppName);
    window->CenterWindow(CefSize(kDefaultWidth, kDefaultHeight));
    window->Show();

    tab_manager_->CreateTab(start_url_, true);
  }

  void OnWindowDestroyed(CefRefPtr<CefWindow> window) override {
    tab_manager_->Shutdown();
    tab_manager_ = nullptr;
    tab_strip_ = nullptr;
    address_bar_ = nullptr;
    content_ = nullptr;
    window_ = nullptr;
  }

  bool CanClose(CefRefPtr<CefWindow> window) override {
    // On laisse d'abord chaque onglet se fermer proprement (événements
    // "beforeunload" des pages). La fenêtre se fermera ensuite.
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
      default:
        return false;
    }
  }

  cef_runtime_style_t GetWindowRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }

  // --- TabManagerObserver ---

  void OnTabCreated(const Tab& tab) override {
    content_->AddChildView(tab.view);
    TabStrip::Update(tab_strip_, tab_manager_);
  }

  void OnTabRemoved(const Tab& tab) override {
    content_->RemoveChildView(tab.view);
    TabStrip::Update(tab_strip_, tab_manager_);
  }

  void OnTabUpdated(const Tab& tab) override {
    TabStrip::Update(tab_strip_, tab_manager_);
    if (tab.id == tab_manager_->active_tab_id()) {
      ShowActiveTab(tab, /*force_address=*/false);
    }
  }

  void OnActiveTabChanged(const Tab* previous, const Tab& active) override {
    TabStrip::Update(tab_strip_, tab_manager_);
    ShowActiveTab(active, /*force_address=*/true);
    // Nouvel onglet : on tape directement l'adresse. Sinon : la page.
    if (active.url.empty()) {
      address_bar_->RequestFocus();
    } else {
      active.view->RequestFocus();
    }
  }

  void OnAllTabsClosed() override {
    window_->Close();
  }

 private:
  // Met à jour la barre d'adresse et le titre de la fenêtre.
  void ShowActiveTab(const Tab& tab, bool force_address) {
    // Ne pas écraser ce que l'utilisateur est en train de taper : la barre
    // d'adresse ne change que si l'adresse de la page a vraiment changé
    // (ou si on vient de changer d'onglet).
    if (force_address || tab.url != shown_url_) {
      SetTextfieldText(address_bar_, tab.url);
      shown_url_ = tab.url;
    }
    // Le titre vient de la page web : il n'est affiché que comme texte brut
    // dans la barre de titre native, jamais interprété.
    window_->SetTitle(tab.title.empty() ? std::string(kAppName)
                                        : tab.title + " - " + kAppName);
  }

  std::string start_url_;
  std::string shown_url_;  // Adresse affichée dans la barre d'adresse.
  CefRefPtr<CefWindow> window_;
  CefRefPtr<TabManager> tab_manager_;
  CefRefPtr<CefPanel> tab_strip_;
  CefRefPtr<CefTextfield> address_bar_;
  CefRefPtr<CefPanel> content_;

  IMPLEMENT_REFCOUNTING(WindowDelegate);
};

}  // namespace

void SetTextfieldText(CefRefPtr<CefTextfield> textfield,
                      const std::string& text) {
  if (!text.empty()) {
    textfield->SetText(text);
    return;
  }
  textfield->SelectAll(false);
  if (textfield->HasSelection()) {
    textfield->ExecuteCommand(CEF_TFC_DELETE);
  }
}

// static
void MainWindow::Create(const std::string& start_url) {
  CEF_REQUIRE_UI_THREAD();
  CefWindow::CreateTopLevelWindow(new WindowDelegate(start_url));
}

}  // namespace gotthard
