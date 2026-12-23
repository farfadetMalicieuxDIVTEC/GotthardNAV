# 0005 — Vue normale cachée : pause, puis fermeture

- **Statut :** accepté (étape 6)
- **Date :** 2026-12-23

## Contexte

Quand un onglet montre la vue sûre, sa vue normale est cachée, mais la page continuait de tourner : scripts, son, échanges avec le site (mesuré le 2026-12-23). C'est l'inverse de ce qu'on attend d'une vue sûre.

## Décision

1. **Pause** : dès que la vue sûre s'affiche, la page de la vue normale est mise en pause. Plus de script, plus de son.
2. **Fermeture** : après 10 minutes de pause, la page est fermée et sa mémoire libérée. On garde son adresse, les pages précédentes de l'onglet et la position de défilement.
3. **Retour** : la page repart là où elle était. Si elle avait été fermée, elle est rechargée, puis remise à la même position.
4. **Les autres onglets ne sont pas concernés** : seule la vue normale d'un onglet en vue sûre est mise en pause. Une musique dans un autre onglet continue.

Une page n'est **pas** fermée si l'utilisateur risque d'y perdre quelque chose :

- il a écrit dedans, coché une case, choisi dans une liste ou joint un fichier ;
- elle a été obtenue en envoyant un formulaire : la recharger l'enverrait une deuxième fois.

Elle n'est pas fermée non plus si un autre onglet en a besoin : même processus, ou script partagé entre onglets (*shared worker*). Le core réessaie alors 10 minutes plus tard.

### Comment : la pause

Chromium sait mettre une page en pause, mais CEF n'a pas de fonction directe pour cela. On utilise la commande `Page.setWebLifecycleState` du protocole DevTools, envoyée par le core (`core/page_pauser.cc`).

SECURITY :

- Tout reste dans le processus principal. Aucun port de débogage n'est ouvert, et les commandes envoyées sont écrites en dur dans le code.
- **On ne reste jamais connecté à une page web.** Chromium attend sans limite une page bloquée quand un outil de débogage y est connecté : une page en boucle sans fin avec une question « Quitter le site ? » ne pouvait plus être fermée, et la fenêtre non plus. La connexion permanente est donc sur la barre d'outils, et la page web n'est connectée que le temps d'une commande.

La pause vise la page présente à ce moment-là. Une page qui arrive ensuite (par exemple après une redirection vers un autre site) est remise en pause à son arrivée.

### Comment : la fermeture

Le core arrête le processus de rendu de la page avec le gestionnaire de tâches de CEF (`CefTaskManager::KillTask`, dans `core/page_closer.cc`). L'onglet reste ouvert, avec son historique : au retour, il suffit de recharger. Chromium oublie la position de défilement avec le processus, c'est donc le core qui la retient.

Pour savoir si une page est remplie, le core utilise deux moyens :

- **pendant la navigation**, il voit passer les touches tapées dans un champ. Il retient seulement « oui, il a écrit », jamais le texte ;
- **juste avant la fermeture**, il pose la question à chaque cadre de la page.

SECURITY :

- La réponse vient du processus d'un site : format vérifié, position bornée, contenu des champs jamais envoyé. Au pire, un site empêche la fermeture de sa propre page.
- CEF ne dit pas directement dans quel processus tourne une page. On le lit au début de l'identifiant de ses cadres, dont le format n'est pas documenté. Si une mise à jour de CEF change ce format, plus aucune page n'est fermée : la mémoire n'est plus libérée (essai 4 ci-dessous), mais aucun autre onglet n'est touché.

### Approches écartées

| Approche | Pourquoi non |
|---|---|
| Cacher la vue, sans plus (avant) | la page continue de tourner |
| `CefBrowserHost::ExecuteDevToolsMethod` sur la page web | plus simple, mais laisse la connexion ouverte : page bloquée impossible à fermer |
| Fermer la page tout de suite | retour lent, et le texte déjà tapé est perdu à chaque bascule |
| Envoyer la vue cachée sur `about:blank`, puis revenir en arrière | garde l'historique et le texte tapé, mais la mémoire n'est pas libérée (mesuré) |
| Détruire la vue de l'onglet, puis en recréer une | libère la mémoire, mais perd les pages précédentes de l'onglet |

## Vérification

Test complet le 2026-12-23 avec le vrai code du core et CEF 158, mais **sous Linux** : scripts, son, cadres et échanges avec le site arrêtés puis relancés, pages arrivées pendant la pause, page bloquée ou plantée, fenêtre réduite, fermeture et retour (délai raccourci), pages remplies gardées, retour au moment exact de la fermeture, fausses réponses d'un processus de rendu piraté. **À refaire à la main sous Windows**, et à chaque mise à jour de CEF :

1. Lancer une musique ou une vidéo, puis cliquer sur le bouclier : le son s'arrête.
2. Descendre dans la page avant de cliquer sur le bouclier, puis revenir : la page est au même endroit.
3. Avec la vue sûre affichée, fermer l'onglet, puis la fenêtre : tout se ferme normalement.
4. Laisser une page en vue sûre plus de 10 minutes : un processus `gotthard.exe` disparaît du Gestionnaire des tâches. Au retour, la page se recharge au même endroit, et « Page précédente » marche toujours.
5. Refaire l'essai 4 après avoir commencé un texte dans un champ : la page n'est pas rechargée, le texte est toujours là.
6. Refaire l'essai 4 avec un deuxième onglet ouvert sur le même site : ce deuxième onglet continue de marcher.

Pour ne pas attendre 10 minutes, mettre `kCloseDelayMs` à `10'000` (10 secondes) dans `core/tab_manager.cc`, le temps de l'essai.

## Limites connues

- Les scripts d'arrière-plan qu'un site partage entre plusieurs onglets (*service worker*, *shared worker*) ne sont pas en pause.
- Une page bloquée dans une boucle sans fin ne peut pas être mise en pause. On peut toujours la fermer.
- Au retour, le son reste en pause : il faut le relancer dans la page.
- Un site peut couper une connexion en direct (appel, jeu, messagerie) pendant la pause.
- Une page fermée perd ce qu'elle gardait seulement en mémoire : avancement d'une vidéo, jeu, dessin, menu déplié, curseur déplacé.
- Au retour après une fermeture, la page est remise à la même hauteur. Si son contenu a changé entre-temps (fil d'actualité), ce n'est plus le même texte. Dans un site où seule une zone au milieu défile, cette zone revient en haut.
- Une page où l'utilisateur a écrit reste en mémoire tant qu'une autre page ne la remplace pas, même si le texte a été envoyé (messagerie, par exemple).
