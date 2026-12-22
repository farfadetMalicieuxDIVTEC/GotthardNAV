# 0003 — safe-engine : processus Rust dans une sandbox Windows

- **Statut :** accepté (étape 5)
- **Date :** 2026-12-21

## Contexte

Le safe-engine affiche des pages web **hostiles** avec notre propre code de rendu. Ce code est jeune et contiendra des bugs. Il faut donc que même un moteur entièrement compromis ne puisse rien faire d'utile à un attaquant : ni lire les fichiers de l'utilisateur, ni accéder au réseau, ni lancer de programme.

## Décision

1. **Rust** pour le moteur (sûreté mémoire). Ses dépendances sont figées dans `safe-engine/Cargo.lock`, et chaque nouvelle dépendance doit être validée.
2. **Processus séparé** `gotthard-safe.exe`, lancé par le core (`core/sandbox_launcher.cc`), un par vue sûre.
3. **Le core télécharge la page** et passe le HTML au moteur. Le moteur n'a **jamais** de réseau, même en mode sûr. CLAUDE.md prévoyait que le moteur recharge l'URL lui-même : ce choix est plus sûr.
4. **Sandbox construite avec les mécanismes de Windows**, les mêmes briques que celles qu'utilise la sandbox de Chromium. Rien n'est inventé :

| Protection | Effet |
|---|---|
| **AppContainer LPAC sans capacité** | pas de réseau, pas d'accès aux fichiers de l'utilisateur ni au registre. Le moteur ne lit que les dossiers ouverts aux LPAC (le dossier de gotthard via `SET_LPAC_ACLS`, et Windows). |
| **Job object** | 1 seul processus (aucun sous-processus), 512 Mio de mémoire au maximum, pas de presse-papiers ni d'accès au bureau, tué automatiquement si gotthard se ferme |
| **Mitigations** | pas d'appels système graphiques (win32k), pas de code généré à l'exécution, DLL signées Microsoft uniquement, pas de DLL réseau ni de faible intégrité, ASLR forcé, arrêt sur corruption du tas |
| **Environnement** | seulement `SystemRoot` et `LOCALAPPDATA` (exigée par Windows pour un AppContainer, qui la remplace par un dossier privé) |
| **Poignées** | seuls les deux tubes de l'IPC sont hérités |
| **Échec** | si une seule protection ne peut pas être mise en place, le moteur **n'est pas lancé** |

5. **Runtime C intégré** (`+crt-static`) : le moteur ne charge que des DLL système, condition pour la règle « DLL signées Microsoft uniquement ».
6. **IPC** : messages à taille limitée et validés des deux côtés ; le moteur s'arrête à la première erreur. Voir [shared/safe_engine_ipc.md](../shared/safe_engine_ipc.md).

## Affichage dans gotthard (vue sûre)

- **Une session par onglet** (`core/safe_session.cc`) : son propre processus `gotthard-safe.exe` sandboxé, son URL, son historique (précédent/suivant), son défilement. Le processus est arrêté quand l'onglet se ferme.
- **Deux sources de pages** : le téléchargement par le core (mode sûr, ci-dessous) et la copie de la vue normale (mode lecture, voir [0004](0004-mode-lecture.md)).
- **Téléchargement par le core** avec `CefURLRequest` : sans cookies ni identifiants (enregistrés ou écrits dans l'adresse), sans cache, 5 Mio au maximum. Les redirections sont suivies à la main (5 au maximum), chacune revalidée (http/https uniquement). Seuls `text/html`, `application/xhtml+xml` et `text/plain` (affiché tel quel) sont acceptés, et annoncés au site par l'en-tête `Accept` : certains refusent de répondre sans lui.
- **Une seule vue d'affichage** pour la fenêtre : la page interne `gotthard://ui/safe.html`, qui montre l'image de l'onglet actif. Elle transmet au core la taille, le défilement et les clics ; un clic sur un lien renvoie `navigate_request`, que le core résout et revalide avant de charger.
- **L'image montrée est toujours celle de la page dont l'adresse est affichée** : elle disparaît dès que l'adresse change ou en cas d'erreur, et chaque image a un numéro unique, même entre onglets. Sinon, un site pourrait passer pour un autre pendant un chargement.
- Le moteur rend la page en pixels réels de l'écran (`scale`), d'où un texte net sur les écrans haute densité.
- Bascule : bouton bouclier, `Ctrl+Maj+S` ou la palette. Revenir à la vue normale charge dans Blink la page affichée en vue sûre si elle a changé.

## Vérification

`ctest` lance `gotthard-sandbox-probe.exe`, un outil **de test uniquement**, dans la même sandbox. Il essaie de lire et d'écrire un fichier, de se connecter en local et vers internet, de lancer un processus, d'allouer 1 Gio et de lire `USERPROFILE`. Tout doit échouer. Constaté le 2026-12-21 sous Windows 11 : tout est bloqué, et Windows refuse même d'initialiser le réseau (`WSAStartup` renvoie l'erreur 10107). Lancée hors sandbox, la même sonde réussit ces actions : le test est donc réellement significatif.

## Conséquences

- **Windows uniquement** pour l'instant (macOS : sandbox `sandbox_init`/App Sandbox ; Linux : seccomp + namespaces, à décider au portage).
- Windows crée une fois un profil AppContainer `gotthard.safeengine` (registre de l'utilisateur et `%LOCALAPPDATA%\Packages\gotthard.safeengine`). Un futur désinstalleur devra appeler `DeleteAppContainerProfile`.
- Le moteur ne peut charger **aucun fichier** : la police d'écriture est intégrée à l'exécutable.
- `gotthard-sandbox-probe.exe` est copié dans le dossier de build pour les tests ; il ne doit **jamais** être distribué.
- Rust (rustup, MIT/Apache-2.0) devient nécessaire pour compiler gotthard.
- Moteur « jouet » : HTML et CSS de base seulement (pas de flex/grid, pas d'images ni de polices du site, alphabet latin/grec/cyrillique de Noto Sans). Les pages modernes s'affichent de façon simplifiée.
