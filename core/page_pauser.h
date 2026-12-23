#pragma once

#include <set>
#include <string>

#include "include/cef_browser.h"
#include "include/cef_registration.h"
#include "include/cef_values.h"

namespace gotthard {

// Met en pause les pages cachées derrière la vue sûre, puis les relance (voir
// docs/0005-vue-cachee.md). CEF n'a pas de fonction directe pour cela : on
// passe par le protocole DevTools de Chromium.
//
// SECURITY: tout reste dans le processus principal : aucun port de débogage
// n'est ouvert, et les commandes sont écrites en dur. La connexion permanente
// se fait sur une page de l'interface, jamais sur une page web : Chromium
// attend sans limite une page bloquée quand on y est connecté, et l'onglet ne
// pourrait plus être fermé. On se connecte donc à la page web seulement le
// temps d'une commande.
// Toutes les méthodes s'appellent sur le thread UI.
class PagePauser {
 public:
  // `ui_browser` : page de l'interface, déjà créée.
  explicit PagePauser(CefRefPtr<CefBrowser> ui_browser);
  ~PagePauser();

  PagePauser(const PagePauser&) = delete;
  PagePauser& operator=(const PagePauser&) = delete;

  // Identifiants des pages ouvertes, interface comprise.
  std::set<std::string> ListPages();
  // Identifiant de la page créée depuis la liste `before`, ou une chaîne vide.
  // Il ne change pas quand on navigue dans l'onglet.
  std::string FindNewPage(const std::set<std::string>& before);

  // Met en pause la page (scripts, son, échanges avec le site), ou la relance.
  // La vue de l'onglet doit être cachée dans les deux cas. Une page ou un
  // cadre arrivé après la pause n'est pas concerné : il faut la redemander.
  void SetPaused(const std::string& page_id, bool paused);

 private:
  class ReplyCatcher;

  // Envoie une commande. Retourne sa réponse si elle est immédiate, ou nullptr.
  // `session_id` : connexion à une page web, vide pour la page de l'interface.
  CefRefPtr<CefDictionaryValue> Call(const std::string& method,
                                     CefRefPtr<CefDictionaryValue> params,
                                     const std::string& session_id);

  CefRefPtr<CefBrowser> ui_browser_;
  CefRefPtr<ReplyCatcher> replies_;
  CefRefPtr<CefRegistration> registration_;
  int last_id_ = 0;
};

}  // namespace gotthard
