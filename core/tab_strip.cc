#include "core/tab_strip.h"

#include <string>

#include "include/base/cef_callback.h"
#include "include/views/cef_box_layout.h"
#include "include/views/cef_button_delegate.h"
#include "include/views/cef_label_button.h"
#include "include/wrapper/cef_closure_task.h"
#include "include/wrapper/cef_helpers.h"

namespace gotthard {

namespace {

// Identifiants des boutons : base + identifiant de l'onglet.
constexpr int kTabButtonIdBase = 100000;
constexpr int kCloseButtonIdBase = 200000;
constexpr int kNewTabButtonId = 300000;

constexpr size_t kMaxTitleLength = 24;  // Caractères affichés par onglet.
constexpr char kActiveFont[] = "Segoe UI, Bold 13px";
constexpr char kNormalFont[] = "Segoe UI, 13px";

// Texte du bouton d'un onglet : titre raccourci, ou « Nouvel onglet ».
CefString TabLabel(const Tab& tab) {
  std::u16string label = CefString(tab.title).ToString16();
  if (label.empty()) {
    label = tab.url.empty() ? u"Nouvel onglet" : CefString(tab.url).ToString16();
  }
  if (label.size() > kMaxTitleLength) {
    size_t cut = kMaxTitleLength;
    // Ne pas couper au milieu d'un caractère codé sur deux unités UTF-16.
    if (label[cut - 1] >= 0xD800 && label[cut - 1] <= 0xDBFF) {
      --cut;
    }
    label = label.substr(0, cut) + u"…";
  }
  return label;
}

// Réagit aux clics sur les boutons de la barre d'onglets.
class TabButtonDelegate : public CefButtonDelegate {
 public:
  explicit TabButtonDelegate(CefRefPtr<TabManager> tab_manager)
      : tab_manager_(tab_manager) {}

  void OnButtonPressed(CefRefPtr<CefButton> button) override {
    const int id = button->GetID();
    // L'action reconstruit la barre d'onglets, donc détruit ce bouton :
    // on l'exécute après la fin de ce clic, jamais pendant.
    if (id == kNewTabButtonId) {
      CefPostTask(TID_UI, base::BindOnce(&TabStripCreateTab, tab_manager_));
    } else if (id >= kCloseButtonIdBase) {
      CefPostTask(TID_UI, base::BindOnce(&TabStripCloseTab, tab_manager_,
                                         id - kCloseButtonIdBase));
    } else if (id >= kTabButtonIdBase) {
      CefPostTask(TID_UI, base::BindOnce(&TabStripActivateTab, tab_manager_,
                                         id - kTabButtonIdBase));
    }
  }

 private:
  static void TabStripCreateTab(CefRefPtr<TabManager> tab_manager) {
    tab_manager->CreateTab(std::string(), true);
  }
  static void TabStripCloseTab(CefRefPtr<TabManager> tab_manager, int tab_id) {
    tab_manager->CloseTab(tab_id);
  }
  static void TabStripActivateTab(CefRefPtr<TabManager> tab_manager,
                                  int tab_id) {
    tab_manager->ActivateTab(tab_id);
  }

  CefRefPtr<TabManager> tab_manager_;

  IMPLEMENT_REFCOUNTING(TabButtonDelegate);
};

}  // namespace

// static
CefRefPtr<CefPanel> TabStrip::Create(CefRefPtr<TabManager> tab_manager) {
  CEF_REQUIRE_UI_THREAD();
  CefRefPtr<CefPanel> panel = CefPanel::CreatePanel(nullptr);
  CefBoxLayoutSettings settings;
  settings.horizontal = true;
  settings.between_child_spacing = 2;
  settings.cross_axis_alignment = CEF_AXIS_ALIGNMENT_CENTER;
  panel->SetToBoxLayout(settings);
  Update(panel, tab_manager);
  return panel;
}

// static
void TabStrip::Update(CefRefPtr<CefPanel> panel,
                      CefRefPtr<TabManager> tab_manager) {
  CEF_REQUIRE_UI_THREAD();
  panel->RemoveAllChildViews();
  CefRefPtr<TabButtonDelegate> delegate = new TabButtonDelegate(tab_manager);

  for (const Tab& tab : tab_manager->tabs()) {
    const bool active = tab.id == tab_manager->active_tab_id();

    CefRefPtr<CefLabelButton> tab_button =
        CefLabelButton::CreateLabelButton(delegate, TabLabel(tab));
    tab_button->SetID(kTabButtonIdBase + tab.id);
    tab_button->SetFontList(active ? kActiveFont : kNormalFont);
    // Info-bulle : titre complet (texte brut, jamais interprété).
    const std::string tooltip = tab.title.empty() ? tab.url : tab.title;
    if (!tooltip.empty()) {
      tab_button->SetTooltipText(tooltip);
    }
    panel->AddChildView(tab_button);

    CefRefPtr<CefLabelButton> close_button =
        CefLabelButton::CreateLabelButton(delegate, u"×");
    close_button->SetID(kCloseButtonIdBase + tab.id);
    close_button->SetTooltipText("Fermer l'onglet (Ctrl+W)");
    panel->AddChildView(close_button);
  }

  CefRefPtr<CefLabelButton> new_tab_button =
      CefLabelButton::CreateLabelButton(delegate, "+");
  new_tab_button->SetID(kNewTabButtonId);
  new_tab_button->SetTooltipText("Nouvel onglet (Ctrl+T)");
  panel->AddChildView(new_tab_button);

  panel->Layout();
}

}  // namespace gotthard
