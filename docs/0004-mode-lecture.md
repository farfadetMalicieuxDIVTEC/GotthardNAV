# 0004 — Mode lecture : copie de la page de la vue normale

- **Statut :** accepté (étape 6)
- **Date :** 2026-12-22

## Contexte

Le *mode sûr* retélécharge la page sans cookies ni session. C'est le plus protecteur, mais beaucoup de pages sont vides sans JavaScript, ou demandent d'être connecté.

Le *mode lecture* affiche dans le safe-engine la page **telle qu'elle est déjà dans la vue normale**, mais sans aucun script. Il faut donc copier cette page depuis le processus de rendu de Chromium, celui qui exécute le code des sites : tout ce qui en sort est considéré comme hostile.

## Décision

1. **La copie est faite dans le processus de rendu de l'onglet**, déjà isolé par la sandbox de Chromium, avec `CefFrame::VisitDOM` (`core/dom_snapshot.cc`). C'est une simple lecture de la page : aucun JavaScript n'est exécuté.
2. **La page est nettoyée pendant la lecture**, élément par élément (`core/snapshot_writer.cc`, C++ pur, testé seul).
3. **Le core envoie une demande numérotée et accepte une seule réponse.** Il ne lit jamais le HTML : il vérifie la taille et le transmet tel quel au moteur, avec `snapshot: true` (voir [shared/safe_engine_ipc.md](../shared/safe_engine_ipc.md)).

### Pourquoi pas `CefFrame::GetSource` ?

Cette fonction donne aussi la page finale, en une ligne. Mais elle envoie tout au core, scripts compris et sans limite de taille, et le nettoyage devrait se faire dans le processus principal, le plus privilégié. C'est l'inverse de nos règles.

## Mesures de sécurité

| Où | Mesure | Code |
|---|---|---|
| Rendu | jetés avec leur contenu : scripts, `<noscript>`, `<template>`, cadres, modules externes, SVG et médias, `<link>`, `<meta>`, `<base>` | `snapshot_writer.cc` |
| Rendu | liste blanche d'attributs, ceux que le moteur utilise : ni `on*`, ni `srcdoc`, ni données cachées du site | `snapshot_writer.cc` |
| Rendu | contenu des champs de formulaire **jamais copié** (mot de passe, carte bancaire…), car certains sites le recopient dans la page | `snapshot_writer.cc`, `dom_snapshot.cc` |
| Rendu | texte échappé : il ne peut pas redevenir une balise | `snapshot_writer.cc` |
| Rendu | 5 Mio et 500 000 étapes de lecture au maximum, parcours sans récursion | `dom_snapshot.cc` |
| Core | réponse acceptée seulement si elle est demandée, attendue (10 s au maximum, 20 s après « Recharger »), du bon format, du cadre principal et ≤ 5 Mio | `dom_snapshot.cc`, `safe_session.cc` |
| Core | l'adresse affichée est celle que connaît le core, jamais une adresse donnée par la page | `client.cc` |
| Moteur | jette encore scripts et `on*`, ne dessine jamais un mot de passe, n'a ni JavaScript, ni réseau, ni fichiers | `safe-engine/` |

Un site qui aurait piraté son processus de rendu pourrait sauter le nettoyage. **La garantie finale est donc le moteur**, qui traite toute page comme hostile, copie ou non. Le nettoyage évite surtout de copier des données inutiles ou privées.

## Comportement

- **Ouvrir** : bouclier, `Ctrl+Maj+S` ou la palette. La lecture s'ouvre en premier : elle est immédiate, sans nouvelle requête au site, et marche aussi sur les pages où on est connecté.
- **Changer de mode** : « Lecture | Sûr », à côté du bouclier (ou la palette). Ces boutons ne sont affichés qu'en vue sûre : ils indiquent aussi le mode en cours.
- **Revenir** : bouclier ou `Ctrl+Maj+S`. La vue normale est retrouvée telle quelle, sans rechargement. Après 10 minutes en vue sûre, elle peut avoir été fermée : elle est alors rechargée au même endroit (voir [0005-vue-cachee.md](0005-vue-cachee.md)).
- **Cliquer sur un lien** ou taper une adresse : la page suivante s'ouvre en **mode sûr**. Elle n'est pas dans la vue normale, il n'y a donc rien à copier : « Lecture » est grisé, car l'ouvrir obligerait à lancer d'abord les scripts de cette page. Un lien réservé aux personnes connectées affichera la version publique du site.
- **Recharger** : la page est vraiment rechargée dans la vue normale, sans l'afficher, puis copiée 2 secondes après la fin du chargement (10 secondes au maximum). Deux exceptions :
  - page obtenue en envoyant un formulaire : elle est seulement recopiée, sinon le formulaire serait envoyé une deuxième fois ;
  - vue normale passée à une autre adresse entre-temps : la page est retéléchargée en mode sûr.
- **Passer du mode sûr à la lecture** après la fermeture de la vue normale : la page est rechargée puis copiée, comme avec « Recharger ».
- **Page précédente** : retrouve la copie (les 5 dernières sont gardées en mémoire, jamais sur le disque), sinon retélécharge la page en mode sûr.

## Vérification

- `ctest` (test `snapshot_writer`) : nettoyage de la page, échappement, limite de taille.
- Test complet le 2026-12-22 avec le vrai code du core et CEF 158, mais **sous Linux** et sans la sandbox du moteur : contenu copié, saisies jamais copiées, aucune requête réseau, navigation, page bloquée ou trop grande, fausses réponses d'un processus de rendu piraté. **À refaire à la main sous Windows.**

## Limites connues

- Copie demandée pendant le chargement : elle est incomplète, car la page est aussitôt mise en pause. « Recharger » la refait.
- « Recharger » charge la page sans l'afficher : ce qu'un site ajoute seulement quand la page est visible peut manquer dans la copie.
- Les feuilles de style externes ne sont pas chargées, comme en mode sûr : des éléments que le site cachait (menus, bandeaux) peuvent apparaître.
- Le contenu des cadres (`<iframe>`) et des composants à « shadow DOM » n'est pas copié.
- Un texte en cours d'écriture dans une zone modifiable de la page (`contenteditable`) fait partie de la page : il est copié. Il reste sur l'ordinateur, dans le moteur sans réseau.
- La vue normale est en pause pendant ce temps : voir [0005-vue-cachee.md](0005-vue-cachee.md).
