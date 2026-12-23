#include "core/ui_bridge.h"

#include <initializer_list>
#include <optional>

#include "include/base/cef_logging.h"
#include "include/cef_parser.h"
#include "include/cef_values.h"
#include "include/wrapper/cef_helpers.h"

#include "core/address_input.h"
#include "core/search_engines.h"
#include "core/settings.h"
#include "core/ui_resources.h"
#include "core/url_input.h"

namespace gotthard {

namespace {

// SECURITY: taille maximale d'un message venant de l'interface.
constexpr size_t kMaxRequestSize = 16 * 1024;

// Codes d'erreur renvoyés à l'interface.
constexpr int kErrorForbidden = 1;
constexpr int kErrorInvalid = 2;
constexpr int kErrorRefused = 3;

// Retrouve la page à partir de l'URL du cadre qui envoie le message.
std::optional<UiBridge::Page> PageFromUrl(const std::string& url) {
  if (url == kToolbarUrl) {
    return UiBridge::Page::kToolbar;
  }
  if (url == kPaletteUrl) {
    return UiBridge::Page::kPalette;
  }
  if (url == kSafeUrl) {
    return UiBridge::Page::kSafe;
  }
  return std::nullopt;
}

std::optional<UiBridge::Page> PageFromName(const std::string& name) {
  if (name == "toolbar") {
    return UiBridge::Page::kToolbar;
  }
  if (name == "palette") {
    return UiBridge::Page::kPalette;
  }
  if (name == "safe") {
    return UiBridge::Page::kSafe;
  }
  return std::nullopt;
}

// SECURITY: le message ne contient que les clés attendues, rien d'autre.
bool HasExactKeys(CefRefPtr<CefDictionaryValue> message,
                  std::initializer_list<const char*> keys) {
  CefDictionaryValue::KeyList present;
  if (!message->GetKeys(present) || present.size() != keys.size()) {
    return false;
  }
  for (const char* key : keys) {
    if (!message->HasKey(key)) {
      return false;
    }
  }
  return true;
}

bool GetInt(CefRefPtr<CefDictionaryValue> message, const char* key, int* out) {
  if (message->GetType(key) != VTYPE_INT) {
    return false;
  }
  *out = message->GetInt(key);
  return true;
}

// Entier compris dans [min, max].
bool GetBoundedInt(CefRefPtr<CefDictionaryValue> message, const char* key,
                   int min, int max, int* out) {
  return GetInt(message, key, out) && *out >= min && *out <= max;
}

std::string ToJson(CefRefPtr<CefDictionaryValue> dictionary) {
  CefRefPtr<CefValue> value = CefValue::Create();
  value->SetDictionary(dictionary);
  return CefWriteJSON(value, JSON_WRITER_DEFAULT).ToString();
}

bool GetString(CefRefPtr<CefDictionaryValue> message,
               const char* key,
               std::string* out) {
  if (message->GetType(key) != VTYPE_STRING) {
    return false;
  }
  *out = message->GetString(key).ToString();
  return true;
}

std::string EventJson(const std::string& type) {
  CefRefPtr<CefDictionaryValue> event = CefDictionaryValue::Create();
  event->SetString("type", type);
  CefRefPtr<CefValue> value = CefValue::Create();
  value->SetDictionary(event);
  return CefWriteJSON(value, JSON_WRITER_DEFAULT).ToString();
}

// SECURITY: transforme la saisie de la barre d'adresse en URL à charger.
// L'URL finale (adresse tapée ou URL de recherche) est toujours revalidée
// par l'analyseur de CEF : http/https uniquement.
std::optional<std::string> AddressInputToUrl(const std::string& input) {
  const AddressInput address = ClassifyAddressInput(input);
  switch (address.kind) {
    case AddressKind::kUrl:
      return NormalizeWebUrl(address.value);
    case AddressKind::kSearch: {
      const SearchEngine* engine =
          FindSearchEngine(CurrentSettings().search_engine);
      return NormalizeWebUrl(BuildSearchUrl(
          engine ? *engine : DefaultSearchEngine(), address.value));
    }
    case AddressKind::kRefused:
      break;
  }
  return std::nullopt;
}

}  // namespace

UiBridge::UiBridge(CefRefPtr<TabManager> tab_manager, UiBridgeDelegate* delegate)
    : tab_manager_(tab_manager), delegate_(delegate) {}

void UiBridge::Shutdown() {
  delegate_ = nullptr;
  tab_manager_ = nullptr;
  pending_events_.clear();
}

bool UiBridge::OnQuery(CefRefPtr<CefBrowser> browser,
                       CefRefPtr<CefFrame> frame,
                       int64_t query_id,
                       const CefString& request,
                       bool persistent,
                       CefRefPtr<Callback> callback) {
  CEF_REQUIRE_UI_THREAD();

  // SECURITY (1) : uniquement depuis le cadre principal d'une page connue de
  // l'interface. Ce Handler n'est de toute façon branché que sur les vues de
  // l'interface (UiClient), jamais sur les onglets web.
  std::optional<Page> page;
  if (frame && frame->IsMain()) {
    page = PageFromUrl(frame->GetURL().ToString());
  }
  if (!page) {
    callback->Failure(kErrorForbidden, "origine refusée");
    return true;
  }
  if (!delegate_ || !tab_manager_) {
    callback->Failure(kErrorForbidden, "fenêtre fermée");
    return true;
  }

  // SECURITY (2) : taille limitée, JSON valide, objet avec un champ "cmd".
  const std::string text = request.ToString();
  if (text.size() > kMaxRequestSize) {
    callback->Failure(kErrorInvalid, "message trop grand");
    return true;
  }
  CefRefPtr<CefValue> value = CefParseJSON(text, JSON_PARSER_RFC);
  if (!value || value->GetType() != VTYPE_DICTIONARY) {
    callback->Failure(kErrorInvalid, "message invalide");
    return true;
  }
  CefRefPtr<CefDictionaryValue> message = value->GetDictionary();
  std::string cmd;
  if (!GetString(message, "cmd", &cmd)) {
    callback->Failure(kErrorInvalid, "commande manquante");
    return true;
  }

  // Abonnement : seule requête persistante autorisée.
  if (cmd == "subscribe") {
    std::string page_name;
    if (!persistent || !HasExactKeys(message, {"cmd", "page"}) ||
        !GetString(message, "page", &page_name) ||
        PageFromName(page_name) != page) {
      callback->Failure(kErrorInvalid, "abonnement invalide");
      return true;
    }
    Subscribe(*page, query_id, callback);
    return true;
  }
  if (persistent) {
    callback->Failure(kErrorInvalid, "requête persistante refusée");
    return true;
  }

  const std::string error = Execute(*page, message);
  if (error.empty()) {
    callback->Success("");
  } else {
    callback->Failure(error == "refusée" ? kErrorRefused : kErrorInvalid, error);
  }
  return true;
}

void UiBridge::OnQueryCanceled(CefRefPtr<CefBrowser> browser,
                               CefRefPtr<CefFrame> frame,
                               int64_t query_id) {
  CEF_REQUIRE_UI_THREAD();
  for (auto it = subscribers_.begin(); it != subscribers_.end(); ++it) {
    if (it->second.query_id == query_id) {
      subscribers_.erase(it);
      return;
    }
  }
}

std::string UiBridge::Execute(Page page, CefRefPtr<CefDictionaryValue> message) {
  std::string cmd;
  GetString(message, "cmd", &cmd);
  const bool from_palette = page == Page::kPalette;

  // SECURITY (3) : liste blanche. Chaque commande vérifie ses champs.
  // Commandes sans argument :
  static const std::set<std::string> kSimpleCommands = {
      "new_tab", "next_tab", "prev_tab", "reload", "back", "forward",
      "focus_address", "palette_close", "palette_dismiss", "quit",
      "toggle_safe_view", "open_reader_view", "open_safe_view"};

  int tab_id = 0;
  std::string input;
  std::string engine_id;
  int width = 0;
  int height = 0;
  int scale = 0;
  int delta = 0;
  int x = 0;
  int y = 0;

  // SECURITY: la page de la vue sûre n'a droit qu'à ses trois commandes, et
  // les autres pages n'y ont pas droit.
  const bool safe_command = cmd == "safe_viewport" || cmd == "safe_scroll" || cmd == "safe_click";
  if ((page == Page::kSafe) != safe_command) {
    return "commande refusée pour cette page";
  }

  if (cmd == "safe_viewport") {
    if (!HasExactKeys(message, {"cmd", "width", "height", "scale"}) ||
        !GetBoundedInt(message, "width", 1, 4096, &width) ||
        !GetBoundedInt(message, "height", 1, 4096, &height) ||
        !GetBoundedInt(message, "scale", 50, 400, &scale)) {
      return "taille invalide";
    }
    tab_manager_->SetSafeViewport(width, height, scale);
    return std::string();
  }
  if (cmd == "safe_scroll") {
    if (!HasExactKeys(message, {"cmd", "delta"}) ||
        !GetBoundedInt(message, "delta", -10'000'000, 10'000'000, &delta)) {
      return "défilement invalide";
    }
    if (SafeSession* safe = tab_manager_->GetActiveSafeSession()) {
      safe->ScrollBy(delta);
    }
    return std::string();
  }
  if (cmd == "safe_click") {
    if (!HasExactKeys(message, {"cmd", "x", "y"}) ||
        !GetBoundedInt(message, "x", 0, 100'000, &x) ||
        !GetBoundedInt(message, "y", 0, 100'000, &y)) {
      return "clic invalide";
    }
    if (SafeSession* safe = tab_manager_->GetActiveSafeSession()) {
      safe->Click(x, y);
    }
    return std::string();
  }

  if (kSimpleCommands.count(cmd)) {
    if (!HasExactKeys(message, {"cmd"})) {
      return "champs inattendus";
    }
  } else if (cmd == "close_tab" || cmd == "activate_tab") {
    if (!HasExactKeys(message, {"cmd", "id"}) ||
        !GetInt(message, "id", &tab_id)) {
      return "identifiant d'onglet invalide";
    }
  } else if (cmd == "navigate") {
    if (!HasExactKeys(message, {"cmd", "input"}) ||
        !GetString(message, "input", &input)) {
      return "adresse invalide";
    }
  } else if (cmd == "set_search_engine") {
    if (!HasExactKeys(message, {"cmd", "id"}) ||
        !GetString(message, "id", &engine_id) ||
        !FindSearchEngine(engine_id)) {
      return "moteur de recherche inconnu";
    }
  } else {
    return "commande inconnue";
  }

  // Une commande lancée depuis la palette la referme.
  if (from_palette && cmd != "palette_dismiss") {
    delegate_->HidePalette();
  }

  if (cmd == "new_tab") {
    tab_manager_->CreateTab(std::string(), true);
  } else if (cmd == "close_tab") {
    tab_manager_->CloseTab(tab_id);
  } else if (cmd == "activate_tab") {
    tab_manager_->ActivateTab(tab_id);
  } else if (cmd == "next_tab") {
    tab_manager_->ActivateNextTab(true);
  } else if (cmd == "prev_tab") {
    tab_manager_->ActivateNextTab(false);
  } else if (cmd == "navigate") {
    // SECURITY: c'est le core, pas l'interface, qui décide si la saisie est
    // une adresse, une recherche, ou doit être refusée.
    std::optional<std::string> url = AddressInputToUrl(input);
    if (!url) {
      return "refusée";
    }
    tab_manager_->LoadInActiveTab(*url);
  } else if (cmd == "toggle_safe_view" || cmd == "open_reader_view" ||
             cmd == "open_safe_view") {
    // Refus (ex. nouvel onglet sans page) : l'interface l'indique.
    const std::string error = cmd == "toggle_safe_view" ? tab_manager_->ToggleSafeView()
                              : cmd == "open_reader_view" ? tab_manager_->OpenReaderView()
                                                          : tab_manager_->OpenSafeView();
    if (!error.empty()) {
      if (from_palette && delegate_) {
        delegate_->FocusActiveTab();
      }
      return "refusée";
    }
  } else if (cmd == "set_search_engine") {
    if (!SetSearchEngine(engine_id)) {
      LOG(WARNING) << "Moteur de recherche changé, mais non enregistré";
    }
    BroadcastState();
  } else if (cmd == "reload") {
    tab_manager_->ReloadActiveTab();
  } else if (cmd == "back") {
    tab_manager_->GoBackInActiveTab();
  } else if (cmd == "forward") {
    tab_manager_->GoForwardInActiveTab();
  } else if (cmd == "focus_address") {
    delegate_->FocusAddressBar();
    return std::string();
  } else if (cmd == "palette_dismiss") {
    delegate_->HidePalette();
    return std::string();
  } else if (cmd == "quit") {
    delegate_->CloseWindow();
    return std::string();
  }

  // Après une commande de la palette (ou Échap), le focus revient à la page.
  if (from_palette && delegate_) {
    delegate_->FocusActiveTab();
  }
  return std::string();
}

void UiBridge::Subscribe(Page page, int64_t query_id, CefRefPtr<Callback> callback) {
  subscribers_[page] = Subscriber{query_id, callback};
  callback->Success(StateJson());
  if (page == Page::kSafe) {
    delegate_->OnSafePageReady();
  }

  // Événements demandés avant que la page soit prête.
  for (auto it = pending_events_.begin(); it != pending_events_.end();) {
    if (it->first == page) {
      callback->Success(EventJson(it->second));
      it = pending_events_.erase(it);
    } else {
      ++it;
    }
  }
}

void UiBridge::BroadcastState() {
  CEF_REQUIRE_UI_THREAD();
  if (subscribers_.empty() || !tab_manager_) {
    return;
  }
  const std::string json = StateJson();
  for (auto& [page, subscriber] : subscribers_) {
    subscriber.callback->Success(json);
  }
}

void UiBridge::SendSafeFrame(int sequence) {
  CefRefPtr<CefDictionaryValue> event = CefDictionaryValue::Create();
  event->SetString("type", "safe_frame");
  event->SetInt("seq", sequence);
  SendJson(Page::kSafe, ToJson(event));
}

void UiBridge::SendSafeStatus(const std::string& status, const std::string& message) {
  CefRefPtr<CefDictionaryValue> event = CefDictionaryValue::Create();
  event->SetString("type", "safe_status");
  event->SetString("status", status);
  event->SetString("message", message);
  SendJson(Page::kSafe, ToJson(event));
}

// Envoie un événement déjà mis en forme. Si la page n'est pas abonnée, il
// est perdu : elle recevra l'état complet en s'abonnant.
void UiBridge::SendJson(Page page, const std::string& json) {
  CEF_REQUIRE_UI_THREAD();
  auto it = subscribers_.find(page);
  if (it != subscribers_.end()) {
    it->second.callback->Success(json);
  }
}

void UiBridge::SendEvent(Page page, const std::string& type) {
  CEF_REQUIRE_UI_THREAD();
  auto it = subscribers_.find(page);
  if (it == subscribers_.end()) {
    pending_events_.insert({page, type});
    return;
  }
  it->second.callback->Success(EventJson(type));
}

std::string UiBridge::StateJson() const {
  CefRefPtr<CefListValue> tabs = CefListValue::Create();
  if (tab_manager_) {
    const int active_id = tab_manager_->active_tab_id();
    size_t index = 0;
    for (const Tab& tab : tab_manager_->tabs()) {
      CefRefPtr<CefDictionaryValue> item = CefDictionaryValue::Create();
      item->SetInt("id", tab.id);
      // Titre et adresse viennent du web : CefWriteJSON les échappe, et
      // l'interface ne les affiche qu'en texte brut.
      item->SetString("title", tab.shown_title());
      item->SetString("url", tab.shown_url());
      item->SetBool("active", tab.id == active_id);
      item->SetBool("safe", tab.safe_active);
      item->SetBool("reader", tab.safe_active && tab.safe && tab.safe->reader_mode());
      item->SetBool("readable", tab.can_read());
      tabs->SetDictionary(index++, item);
    }
  }
  CefRefPtr<CefListValue> engines = CefListValue::Create();
  size_t engine_index = 0;
  for (const SearchEngine& engine : SearchEngines()) {
    CefRefPtr<CefDictionaryValue> item = CefDictionaryValue::Create();
    item->SetString("id", std::string(engine.id));
    item->SetString("name", std::string(engine.name));
    engines->SetDictionary(engine_index++, item);
  }

  CefRefPtr<CefDictionaryValue> state = CefDictionaryValue::Create();
  state->SetList("tabs", tabs);
  state->SetString("searchEngine", CurrentSettings().search_engine);
  state->SetList("searchEngines", engines);

  CefRefPtr<CefDictionaryValue> event = CefDictionaryValue::Create();
  event->SetString("type", "state");
  event->SetDictionary("state", state);

  CefRefPtr<CefValue> value = CefValue::Create();
  value->SetDictionary(event);
  return CefWriteJSON(value, JSON_WRITER_DEFAULT).ToString();
}

}  // namespace gotthard
