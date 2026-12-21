#pragma once

// Durée de vie de l'application : CEF exige de ne quitter qu'après la
// fermeture de tous les navigateurs (onglets et vues de l'interface).
// Toutes ces fonctions s'appellent sur le thread UI.
namespace gotthard::lifetime {

void OnBrowserCreated();
void OnBrowserClosed();

// Quitte dès que plus aucun navigateur n'existe (immédiatement si c'est déjà
// le cas).
void QuitWhenAllBrowsersClosed();

}  // namespace gotthard::lifetime
