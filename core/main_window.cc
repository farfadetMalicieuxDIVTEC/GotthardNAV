#include "core/main_window.h"

#include <windows.h>

#include <optional>

#include "include/views/cef_box_layout.h"
#include "include/views/cef_browser_view.h"
#include "include/views/cef_browser_view_delegate.h"
#include "include/views/cef_textfield.h"
#include "include/views/cef_textfield_delegate.h"
#include "include/views/cef_window.h"
#include "include/views/cef_window_delegate.h"
#include "include/wrapper/cef_helpers.h"

#include "core/url_input.h"

namespace gotthard {

namespace {

constexpr char kAppName[] = "gotthard";
constexpr char kAddressPlaceholder[] = "Saisir une adresse";
constexpr char kAddressRefused[] =
    "Adresse refusée : seules les adresses http et https sont autorisées";
constexpr int kDefaultWidth = 1280;
constexpr int kDefaultHeight = 800;

// Barre d'adresse : charge l'adresse tapée quand on appuie sur Entrée.
class AddressBarDelegate : public CefTextfieldDelegate {
 public:
  AddressBarDelegate() = default;

  bool OnKeyboardEvent(CefRefPtr<CefTextfield> textfield,
                       const CefKeyboardInputEvent& event) override {
    if (event.type != CEF_KEY_EVENT_RAWKEYDOWN ||
        event.windows_key_code != VK_RETURN) {
      return false;  // Les autres touches gardent leur comportement normal.
    }

    CefRefPtr<CefBrowserView> browser_view = GetBrowserView(textfield);
    if (!browser_view || !browser_view->GetBrowser()) {
      return true;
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
    browser_view->GetBrowser()->GetMainFrame()->LoadURL(*url);
    browser_view->RequestFocus();
    return true;
  }

 private:
  static CefRefPtr<CefBrowserView> GetBrowserView(
      CefRefPtr<CefTextfield> textfield) {
    CefRefPtr<CefWindow> window = textfield->GetWindow();
    if (!window) {
      return nullptr;
    }
    CefRefPtr<CefView> view = window->GetViewForID(MainWindow::kBrowserViewId);
    return view ? view->AsBrowserView() : nullptr;
  }

  IMPLEMENT_REFCOUNTING(AddressBarDelegate);
};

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

// Fenêtre : place les vues et gère la fermeture propre du navigateur.
class WindowDelegate : public CefWindowDelegate {
 public:
  WindowDelegate(CefRefPtr<CefTextfield> address_bar,
                 CefRefPtr<CefBrowserView> browser_view)
      : address_bar_(address_bar), browser_view_(browser_view) {}

  void OnWindowCreated(CefRefPtr<CefWindow> window) override {
    // Disposition verticale : barre d'adresse (hauteur fixe) puis la page
    // (prend toute la place restante grâce au flex à 1).
    CefBoxLayoutSettings layout_settings;
    layout_settings.horizontal = false;
    CefRefPtr<CefBoxLayout> layout = window->SetToBoxLayout(layout_settings);
    window->AddChildView(address_bar_);
    window->AddChildView(browser_view_);
    layout->SetFlexForView(browser_view_, 1);

    window->SetTitle(kAppName);
    window->CenterWindow(CefSize(kDefaultWidth, kDefaultHeight));
    window->Show();
    address_bar_->RequestFocus();
  }

  void OnWindowDestroyed(CefRefPtr<CefWindow> window) override {
    address_bar_ = nullptr;
    browser_view_ = nullptr;
  }

  bool CanClose(CefRefPtr<CefWindow> window) override {
    // On laisse d'abord le navigateur se fermer proprement (événements
    // "beforeunload" de la page, etc.). La fenêtre se fermera ensuite.
    CefRefPtr<CefBrowser> browser = browser_view_->GetBrowser();
    return browser ? browser->GetHost()->TryCloseBrowser() : true;
  }

  cef_runtime_style_t GetWindowRuntimeStyle() override {
    return CEF_RUNTIME_STYLE_ALLOY;
  }

 private:
  CefRefPtr<CefTextfield> address_bar_;
  CefRefPtr<CefBrowserView> browser_view_;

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
void MainWindow::Create(CefRefPtr<CefClient> client,
                        const std::string& start_url) {
  CEF_REQUIRE_UI_THREAD();

  CefRefPtr<CefTextfield> address_bar =
      CefTextfield::CreateTextfield(new AddressBarDelegate());
  address_bar->SetID(kAddressBarId);
  address_bar->SetPlaceholderText(kAddressPlaceholder);

  CefBrowserSettings browser_settings;
  CefRefPtr<CefBrowserView> browser_view = CefBrowserView::CreateBrowserView(
      client, start_url, browser_settings, nullptr, nullptr,
      new BrowserViewDelegate());
  browser_view->SetID(kBrowserViewId);

  CefWindow::CreateTopLevelWindow(new WindowDelegate(address_bar, browser_view));
}

}  // namespace gotthard
