# 0005 — Vue normale cachée : pause, puis fermeture

- **Statut :** accepté (étape 6)
- **Date :** 2026-12-23

## Contexte

Quand un onglet montre la vue sûre, sa vue normale est cachée, mais la page continuait de tourner : scripts, son, échanges avec le site (mesuré le 2026-12-23). C'est l'inverse de ce qu'on attend d'une vue sûre.

## Décision

1. **Pause** : dès que la vue sûre s'affiche, la page de la vue normale est mise en pause. Plus de script, plus de son.
2. **Fermeture** (pas encore fait) : après 10 minutes de pause, la page est fermée et sa mémoire libérée. On garde son adresse et la position de défilement.
3. **Retour** : la page repart là où elle était. Si elle avait été fermée, elle est rechargée, puis remise à la même position.
4. **Les autres onglets ne sont pas concernés** : seule la vue normale d'un onglet en vue sûre est mise en pause. Une musique dans un autre onglet continue.

### Comment

Chromium sait mettre une page en pause, mais CEF n'a pas de fonction directe pour cela. On utilise la commande `Page.setWebLifecycleState` du protocole DevTools, envoyée par le core (`core/page_pauser.cc`).

SECURITY :

- Tout reste dans le processus principal. Aucun port de débogage n'est ouvert, et les commandes envoyées sont écrites en dur dans le code.
- **On ne reste jamais connecté à une page web.** Chromium attend sans limite une page bloquée quand un outil de débogage y est connecté : une page en boucle sans fin avec une question « Quitter le site ? » ne pouvait plus être fermée, et la fenêtre non plus. La connexion permanente est donc sur la barre d'outils, et la page web n'est connectée que le temps d'une commande.

La pause vise la page présente à ce moment-là. Une page qui arrive ensuite (par exemple après une redirection vers un autre site) est remise en pause à son arrivée.

### Approches écartées

| Approche | Pourquoi non |
|---|---|
| Cacher la vue, sans plus (avant) | la page continue de tourner |
| `CefBrowserHost::ExecuteDevToolsMethod` sur la page web | plus simple, mais laisse la connexion ouverte : page bloquée impossible à fermer |
| Fermer la page tout de suite | retour lent, et le texte déjà tapé est perdu à chaque bascule |
| Envoyer la vue cachée sur `about:blank`, puis revenir en arrière | garde l'historique et le texte tapé, mais la mémoire n'est pas libérée (mesuré) |

## Vérification

Test complet le 2026-12-23 avec le vrai code du core et CEF 158, mais **sous Linux** : scripts, son, cadres et échanges avec le site arrêtés puis relancés, pages arrivées pendant la pause, page bloquée ou plantée, fenêtre réduite. **À refaire à la main sous Windows**, et à chaque mise à jour de CEF :

1. Lancer une musique ou une vidéo, puis cliquer sur le bouclier : le son s'arrête.
2. Descendre dans la page avant de cliquer sur le bouclier, puis revenir : la page est au même endroit.
3. Avec la vue sûre affichée, fermer l'onglet, puis la fenêtre : tout se ferme normalement.

## Limites connues

- Les scripts d'arrière-plan qu'un site partage entre plusieurs onglets (*service worker*, *shared worker*) ne sont pas en pause.
- Une page bloquée dans une boucle sans fin ne peut pas être mise en pause. On peut toujours la fermer.
- Au retour, le son reste en pause : il faut le relancer dans la page.
- Un site peut couper une connexion en direct (appel, jeu, messagerie) pendant la pause.
