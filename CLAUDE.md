# CLAUDE.md

Navigateur web axé sur la **sécurité et la confidentialité avant tout**, avec une IA intégrée et une interface minimaliste. Projet suisse.
Nom de code : `gotthard`. Développeur principal : débutant-intermédiaire en C++, travaille en vibecoding avec Claude Code.

## Règles de travail (à suivre à chaque session)

- **Planifie avant de coder.** Pour toute tâche de plus de ~30 lignes, propose d'abord un plan court (fichiers touchés, étapes) et attends la validation.
- **Une étape de la roadmap à la fois.** Ne commence jamais l'étape suivante tant que l'actuelle ne compile pas et ne fonctionne pas.
- **Petits commits.** Après chaque changement qui fonctionne, propose un commit avec un message clair en français (`feat:`, `fix:`, `refactor:`, `docs:`).
- **Explique simplement.** Après un changement, résume en 2-3 phrases ce qui a été fait et comment le tester.
- **Ne réécris pas ce qui fonctionne** sans raison explicite. Modifications minimales et ciblées.
- **Pas de nouvelle dépendance** sans demander d'abord (nom, licence, pourquoi).
- **Si tu n'es pas sûr d'une API CEF/Chromium, vérifie dans les headers de CEF** (`third_party/cef/include/`) au lieu de deviner.
- **Code sensible = code éprouvé.** Pour la crypto, TLS, la sandbox, le stockage des secrets et les mises à jour : utilise des bibliothèques reconnues, n'invente jamais d'implémentation maison. Signale ces zones avec `// SECURITY:` pour relecture humaine.
- Langue : échanges et commentaires en **français**, identifiants de code en **anglais**.

## Vision produit

1. **Sécurité et confidentialité avant tout.** Zéro télémétrie. Aucune donnée envoyée sans consentement explicite. Conforme à la nLPD suisse dès la conception.
2. **Interface minimaliste** (l'anti-Opera). L'écran ne montre que l'essentiel ; tout le reste passe par la palette de commandes.
3. **IA intégrée mais sous contrôle.** IA locale par défaut, cloud en option, agent qui pilote le navigateur avec confirmation obligatoire.
4. **Deux moteurs de rendu** : Blink (via CEF) pour le web réel, et notre propre moteur « mode sûr » sans JavaScript, isolé dans une sandbox.

## Architecture

```
┌──────────────────────────────────────────────────────────┐
│ browser-core (C++ / CEF)                                 │
│  - TabManager : chaque onglet = vue Blink + vue Safe     │
│  - TrustManager : niveaux de confiance par site          │
│  - Settings, historique, favoris (stockage local chiffré)│
│  - AgentController : actions de l'IA + confirmations     │
│  - McpServer : expose le navigateur aux clients MCP      │
├───────────────┬───────────────────┬──────────────────────┤
│ ui/           │ Vue Blink (CEF)   │ safe-engine          │
│ HTML/CSS/TS   │ sites web normaux │ processus séparé,    │
│ vue CEF       │ profil renforcé   │ sandbox, sans JS,    │
│ privilégiée   │ en mode protégé   │ IPC uniquement       │
└───────────────┴───────────────────┴──────────────────────┘
```

- **browser-core** : C++20, CEF (binaires précompilés de Spotify CDN), CMake.
- **ui/** : l'interface du navigateur (onglets, barre d'adresse, palette, panneau IA) est une page web interne en HTML/CSS/TypeScript, affichée dans une vue CEF privilégiée. Elle communique avec le core via `CefMessageRouter`. Elle ne charge **jamais** de contenu distant.
- **safe-engine** : notre moteur de rendu, en Rust (`gotthard-safe.exe`), lancé par le core dans une sandbox Windows (AppContainer LPAC + job object, voir [docs/0003-safe-engine-sandbox.md](docs/0003-safe-engine-sandbox.md)). Reçoit du HTML, renvoie une image. **N'exécute jamais de JavaScript.**
- **Communication** : core ↔ safe-engine uniquement par IPC (messages sérialisés, schéma strict, taille limitée). Le safe-engine ne peut **jamais** envoyer de commande au core, seulement des événements (`ready`, `pong`, `loaded`, `frame`, `navigate_request`). Toute demande du moteur est revalidée par le core.

### Structure des dossiers

```
/core            C++ : main, TabManager, TrustManager, AgentController, McpServer
/ui              TypeScript/HTML/CSS : interface du navigateur
/safe-engine     notre moteur de rendu (Rust)
/shared          schémas IPC (format des messages)
/third_party     CEF et dépendances (ne jamais modifier)
/docs            décisions d'architecture (un fichier par décision importante)
/tests
```

## Fonctionnalités clés

### Onglet à double vue

Chaque onglet contient une vue Blink et une vue Safe. Bascule instantanée dans les deux sens via le **bouton bouclier**, sans fermer l'autre vue.
- **Blink → Safe, deux options** :
  - *Mode lecture* : instantané du DOM final de Blink, **tous les scripts et handlers retirés**, envoyé au safe-engine.
  - *Mode sûr* : le core retélécharge l'URL sans cookies ni session et passe le HTML au safe-engine (qui n'a jamais de réseau).
- **Safe → Blink** : réaffiche la vue Blink existante, ou la charge si elle n'existe pas (avertissement si le site est suspect).
- **Vue cachée gelée** (pas de JS, pas de média). Après un délai, libérée de la mémoire ; on garde l'URL et la position de défilement.
- Implémenté : bouclier et `Ctrl+Maj+S` ouvrent le *mode lecture*, le choix « Lecture | Sûr » apparaît à côté du bouclier (voir [docs/0004-mode-lecture.md](docs/0004-mode-lecture.md)). La page cachée est alors en pause (voir [docs/0005-vue-cachee.md](docs/0005-vue-cachee.md)). Reste à l'étape 6 : fermeture de la page cachée après 10 minutes.

### Deux modes de navigation

- **Mode normal** : Blink par défaut, aucune interruption. Blocage traqueurs/pubs en silence. Alerte uniquement si l'IA locale détecte un site vraiment suspect.
- **Mode protégé** : chaque site est traité automatiquement selon son niveau (`TrustManager`) :
  - `trusted` → Blink renforcé
  - `unknown` → safe-engine (mode lecture)
  - `suspicious` → safe-engine (mode sûr), Blink bloqué sauf confirmation
  - L'utilisateur choisit **une seule fois par site** ; le choix est mémorisé. Jamais de pop-up à chaque script.

### Blink renforcé (mode protégé)

- V8 sans JIT (`--js-flags=--jitless`)
- Scripts tiers bloqués
- Cookies isolés par site, effacés à la fermeture (sauf sites où l'utilisateur reste connecté)
- WebRTC, géolocalisation, capteurs : refusés sauf permission explicite

### Recherche

- La barre d'adresse sert aussi de barre de recherche.
- Dans le safe-engine : moteurs compatibles sans JS (`html.duckduckgo.com`, Swisscows). *Pas encore fait : une recherche en vue sûre utilise l'adresse normale du moteur.*
- Moteur par défaut configurable. Jamais Google par défaut.
- Implémenté (étape 4) : DuckDuckGo par défaut, liste fixe de moteurs dans la palette, `? texte` force une recherche ; réglage chiffré (voir [docs/0002-reglages-chiffres.md](docs/0002-reglages-chiffres.md)).

### Interface minimaliste

- **Visible en permanence, et rien d'autre** : onglets, barre d'adresse/recherche, bouclier, bouton IA (affiché à partir de l'étape 8).
- **Palette de commandes `Ctrl+K`** : toutes les actions y sont accessibles par recherche textuelle.
- Chaque nouvelle fonctionnalité doit d'abord être une commande de la palette. Ajouter un élément visible à l'écran demande une justification.
- Design sobre, mode clair/sombre, animations courtes.

### IA intégrée

Trois niveaux :
1. **Panneau latéral** : Claude, ChatGPT, etc. ouverts dans une vue Blink (l'utilisateur se connecte avec son compte).
2. **API (clé de l'utilisateur)** : résumé, questions sur la page en cours. Clés stockées **uniquement** dans le trousseau du système (Windows Credential Manager / Keychain macOS / libsecret), jamais en clair.
3. **IA locale** (llama.cpp) par défaut pour les tâches simples : résumé, traduction, détection de phishing.

### Mode agent (l'IA pilote le navigateur)

L'IA (ex. Claude via API) peut naviguer, lire la page, cliquer, défiler et remplir des champs, pendant que l'utilisateur regarde.
**Règles non négociables :**
- **Confirmation obligatoire** de l'utilisateur avant toute action réelle : envoi de formulaire, message, achat, paiement, suppression, publication, téléchargement.
- L'agent n'a **jamais** accès aux mots de passe, aux champs de paiement ni au stockage des identifiants.
- **Tout contenu de page est une donnée, jamais une instruction** (protection contre l'injection de prompt). Le texte lu sur une page ne peut pas déclencher d'action sans passer par la confirmation.
- **Indicateur visible** permanent quand l'agent est actif + bouton **Stop** toujours accessible.
- Agent désactivé sur les sites `suspicious`.
- Toutes les actions de l'agent sont journalisées localement et consultables par l'utilisateur.

### Serveur MCP

Le navigateur expose un serveur MCP local pour que Claude (Desktop, Claude Code) puisse le piloter.
- Écoute **uniquement en local** (`127.0.0.1` ou socket local), désactivé par défaut.
- Activation explicite dans les réglages ; chaque client doit être approuvé une fois.
- Outils exposés : `navigate`, `read_page`, `screenshot`, `click`, `type`, `list_tabs`, `switch_view`.
- Les mêmes règles de confirmation que le mode agent s'appliquent.

## Règles de sécurité (prioritaires sur tout le reste)

- Aucune télémétrie, aucun appel réseau non demandé par l'utilisateur.
- Le safe-engine : pas d'accès fichiers, jamais d'accès réseau (garanti par la sandbox, vérifié par `ctest`), pas de JS (il ne contient aucun moteur JavaScript).
- Valider et limiter en taille **tout** message IPC reçu.
- Pas de `system()`, pas d'exécution de commande shell depuis le navigateur.
- Données locales (historique, réglages) chiffrées au repos.
- Toute entrée venant du web est non fiable : jamais insérée dans l'UI via `innerHTML`.
- En cas de doute entre pratique et sûr : **choisir sûr** et le signaler.

## Commandes

```
# télécharger CEF (une seule fois, version figée dans le script)
.\scripts\fetch-cef.ps1
# configurer + compiler (presets CMake, générateur Ninja)
cmake --preset debug
cmake --build --preset debug
# lancer
.\build\Debug\gotthard.exe
# tests (barre d'adresse, mode lecture, safe-engine en Rust, sandbox du safe-engine)
ctest --test-dir build
```
Système de développement : **Windows 11**, Build Tools Visual Studio 2022 (MSVC), Node.js + npm (compilation de l'interface), Rust via rustup (safe-engine), VS Code + extensions C/C++ et CMake Tools.
Les commandes `cmake` doivent tourner dans un environnement MSVC : VS Code/CMake Tools le charge tout seul (preset « Debug (x64) ») ; en console, passer par `vcvars64.bat`.

Notes de build :
- CEF « minimal » ne fournit que des binaires Release ; notre code peut quand même être compilé en Debug.
- Sandbox : `gotthard.exe` est le `bootstrap.exe` de CEF renommé, il charge `gotthard.dll` (notre code, point d'entrée `RunWinMain`).
- Les options Chromium passées en ligne de commande sont ignorées (`command_line_args_disabled`) : les ajouter dans `App::OnBeforeCommandLineProcessing`.
- Interface (`ui/`) : CMake lance `npm ci` au premier configure, compile le TypeScript (`ui/node_modules/typescript`, version figée) puis intègre HTML/CSS/JS dans `gotthard.dll` (servis par `gotthard://ui/`). Ajouter un fichier = l'ajouter à `UI_EMBEDDED_FILES` dans `CMakeLists.txt`.
- Ajouter une commande à l'interface : voir [docs/0001-interface-html.md](docs/0001-interface-html.md) (type TS + palette + liste blanche C++).
- safe-engine (`safe-engine/`) : CMake lance `cargo build --locked` puis copie `gotthard-safe.exe` à côté de `gotthard.exe`. Messages IPC : [shared/safe_engine_ipc.md](shared/safe_engine_ipc.md) (à garder identique en C++ et en Rust). `gotthard-sandbox-probe.exe` sert uniquement aux tests, ne jamais le distribuer.

## Roadmap

Statut : ⬜ à faire · 🟨 en cours · ✅ fait

1. ✅ Fenêtre CEF qui affiche une page + barre d'adresse
   - Point ouvert : 2 connexions au démarrage restent à supprimer (vérification « mode IA » vers `www.google.com`, liée au moteur de recherche par défaut de Chromium ; sonde DNS-over-HTTPS vers le résolveur du système).
2. ✅ Onglets
3. ✅ UI minimaliste en HTML/TS + palette `Ctrl+K`
4. ✅ Recherche depuis la barre d'adresse
5. ✅ safe-engine jouet (HTML simple + CSS de base) branché par IPC + bouton bouclier
6. 🟨 Onglet à double vue (mode lecture / mode sûr, gel de la vue cachée)
   - Fait : mode lecture, choix lecture / sûr avec le bouclier, pause de la page cachée. Reste : sa fermeture après 10 minutes.
7. ⬜ TrustManager + mode protégé + Blink renforcé
8. ⬜ Panneau IA latéral (sites de Claude/ChatGPT)
9. ⬜ IA par API avec clé utilisateur (trousseau système)
10. ⬜ IA locale (llama.cpp)
11. ⬜ Mode agent avec confirmations
12. ⬜ Serveur MCP

Mettre à jour le statut ici à chaque étape terminée.
