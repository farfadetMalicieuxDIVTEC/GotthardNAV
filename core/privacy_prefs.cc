#include "core/privacy_prefs.h"

#include "include/base/cef_logging.h"
#include "include/cef_request_context.h"
#include "include/cef_values.h"
#include "include/wrapper/cef_helpers.h"

namespace gotthard {

namespace {

// Noms internes à Chromium, vérifiés avec CEF 158. Si une mise à jour de CEF en
// renomme un, le réglage est refusé et l'erreur est écrite dans gotthard.log.
constexpr char kSpellcheckEnabled[] = "browser.enable_spellchecking";
constexpr char kSpellcheckDictionary[] = "spellcheck.dictionary";
constexpr char kSpellcheckDictionaries[] = "spellcheck.dictionaries";
constexpr char kSecureDnsMode[] = "dns_over_https.mode";
constexpr char kPasswordLeakCheck[] = "profile.password_manager_leak_detection";

CefRefPtr<CefValue> StringValue(const char* text) {
  CefRefPtr<CefValue> value = CefValue::Create();
  value->SetString(text);
  return value;
}

void SetDefault(CefRawPtr<CefPreferenceRegistrar> registrar,
                const char* name,
                CefRefPtr<CefValue> value) {
  CefString error;
  if (!registrar->SetDefaultPreference(name, value, error)) {
    LOG(ERROR) << "Préférence " << name << " refusée : " << error.ToString();
  }
}

void Set(CefRefPtr<CefPreferenceManager> manager,
         const char* name,
         CefRefPtr<CefValue> value) {
  CefString error;
  if (!manager->SetPreference(name, value, error)) {
    LOG(ERROR) << "Préférence " << name << " refusée : " << error.ToString();
  }
}

}  // namespace

void RegisterPrivacyDefaults(cef_preferences_type_t type,
                             CefRawPtr<CefPreferenceRegistrar> registrar) {
  if (type != CEF_PREFERENCES_TYPE_REQUEST_CONTEXT) {
    return;
  }
  // SECURITY: correcteur orthographique coupé. Il télécharge ses dictionnaires
  // chez Google, au démarrage ou au premier texte tapé dans une page.
  CefRefPtr<CefValue> disabled = CefValue::Create();
  disabled->SetBool(false);
  SetDefault(registrar, kSpellcheckEnabled, disabled);
  SetDefault(registrar, kSpellcheckDictionary, StringValue(""));

  // SECURITY: à chaque connexion à un compte, Chromium demande à Google si le
  // mot de passe a fuité (empreinte de l'identifiant + données chiffrées).
  SetDefault(registrar, kPasswordLeakCheck, disabled);
}

void ApplyPrivacyPrefs() {
  CEF_REQUIRE_UI_THREAD();
  // SECURITY: aucune langue pour le correcteur. Même coupé, il télécharge le
  // dictionnaire des langues déjà enregistrées dans le profil, et Chromium en
  // enregistre une tout seul à la création d'un profil sous Windows.
  CefRefPtr<CefValue> no_language = CefValue::Create();
  no_language->SetList(CefListValue::Create());
  Set(CefRequestContext::GetGlobalContext(), kSpellcheckDictionaries,
      no_language);

  // SECURITY: DNS chiffré coupé jusqu'à la première page ouverte. Sinon,
  // Chromium teste le serveur DNS 5 secondes après le lancement. À faire ici et
  // pas dans RegisterPrivacyDefaults() : Chromium y remet son mode par défaut.
  Set(CefPreferenceManager::GetGlobalPreferenceManager(), kSecureDnsMode,
      StringValue("off"));
}

void EnableSecureDns() {
  CEF_REQUIRE_UI_THREAD();
  static bool enabled = false;
  if (enabled) {
    return;
  }
  enabled = true;
  Set(CefPreferenceManager::GetGlobalPreferenceManager(), kSecureDnsMode,
      StringValue("automatic"));
}

}  // namespace gotthard
