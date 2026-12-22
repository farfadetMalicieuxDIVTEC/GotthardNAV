#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>

#include "include/wrapper/cef_message_router.h"

#include "core/tab_manager.h"

namespace gotthard {

// Actions de fenêtre que l'interface peut demander (implémenté par la fenêtre).
class UiBridgeDelegate {
 public:
  virtual void HidePalette() = 0;
  virtual void FocusAddressBar() = 0;
  virtual void FocusActiveTab() = 0;
  virtual void CloseWindow() = 0;
  // La page de la vue sûre vient de s'abonner : lui envoyer l'état actuel.
  virtual void OnSafePageReady() = 0;

 protected:
  ~UiBridgeDelegate() = default;
};

// Pont entre les pages gotthard://ui/ et le core.
//
// SECURITY: point d'entrée le plus sensible du navigateur. Chaque message est
// vérifié (origine, taille, format JSON, liste blanche de commandes, type de
// chaque champ). Voir docs/0001-interface-html.md.
class UiBridge : public CefMessageRouterBrowserSide::Handler {
 public:
  enum class Page { kToolbar, kPalette, kSafe };

  UiBridge(CefRefPtr<TabManager> tab_manager, UiBridgeDelegate* delegate);

  // La fenêtre est détruite : plus aucune commande n'est exécutée.
  void Shutdown();

  // Envoie l'état (liste des onglets) à toutes les pages abonnées.
  void BroadcastState();
  // Envoie un événement simple ("focus_address", "palette_open") à une page.
  // Si la page n'est pas encore prête, il est livré à son abonnement.
  void SendEvent(Page page, const std::string& type);

  // Vue sûre : nouvelle image à afficher (numéro donné par SetSafeFrame(), 0 :
  // cacher l'image), et état ("loading", "ready", "error") avec un message
  // pour l'utilisateur.
  void SendSafeFrame(int sequence);
  void SendSafeStatus(const std::string& status, const std::string& message);

  // CefMessageRouterBrowserSide::Handler
  bool OnQuery(CefRefPtr<CefBrowser> browser,
               CefRefPtr<CefFrame> frame,
               int64_t query_id,
               const CefString& request,
               bool persistent,
               CefRefPtr<Callback> callback) override;
  void OnQueryCanceled(CefRefPtr<CefBrowser> browser,
                       CefRefPtr<CefFrame> frame,
                       int64_t query_id) override;

 private:
  struct Subscriber {
    int64_t query_id = 0;
    CefRefPtr<Callback> callback;
  };

  // Exécute une commande validée. Retourne un message d'erreur, ou une
  // chaîne vide si tout s'est bien passé.
  std::string Execute(Page page, CefRefPtr<CefDictionaryValue> message);
  void Subscribe(Page page, int64_t query_id, CefRefPtr<Callback> callback);
  std::string StateJson() const;
  void SendJson(Page page, const std::string& json);

  CefRefPtr<TabManager> tab_manager_;
  UiBridgeDelegate* delegate_;   // nullptr après Shutdown().
  std::map<Page, Subscriber> subscribers_;
  std::set<std::pair<Page, std::string>> pending_events_;
};

}  // namespace gotthard
