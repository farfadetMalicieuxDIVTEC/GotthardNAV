# 0001 — Interface en HTML/TS servie par `gotthard://ui/`

- **Statut :** accepté (étape 3)
- **Date :** 2026-12-21

## Contexte

L'interface du navigateur (onglets, barre d'adresse, palette `Ctrl+K`) doit être facile à faire évoluer et sobre. En HTML/CSS/TypeScript, on itère bien plus vite qu'avec les Views natives de CEF. Mais une page qui pilote le navigateur est **privilégiée** : si une page web pouvait se faire passer pour elle, elle pourrait ouvrir des onglets, naviguer, etc.

## Décision

1. **Deux vues privilégiées** (`CefBrowserView`, style Alloy) :
   - `gotthard://ui/toolbar.html` : barre du haut (onglets + adresse) ;
   - `gotthard://ui/palette.html` : palette, en surimpression (`CefWindow::AddOverlayView`), visible seulement après `Ctrl+K`.
2. **Fichiers intégrés dans `gotthard.dll`** à la compilation (`cmake/embed_ui.cmake`). Aucun fichier de l'interface sur le disque à côté de l'exécutable ; liste blanche explicite dans `CMakeLists.txt`.
3. **Le core reste la source de vérité.** L'interface ne fait qu'afficher l'état envoyé par le core et lui transmettre des commandes. C'est le core qui décide (ex. si une adresse est acceptable).
4. **Canal : `CefMessageRouter`**, fonction JS `window.gotthardQuery`.

## Mesures de sécurité

| Couche | Mesure | Code |
|---|---|---|
| Schéma | `gotthard://` déclaré `DISPLAY_ISOLATED` : une page web ne peut ni l'afficher ni l'ouvrir | `ui_resources.cc` |
| Serveur de fichiers | ne sert que les navigateurs dont le client est un `UiClient` ; liste blanche de fichiers | `ui_resources.cc` |
| Onglets web | toute navigation vers `gotthard:` est annulée | `client.cc` (`OnBeforeBrowse`) |
| Rendu | `gotthardQuery` injectée uniquement dans le cadre principal des pages `gotthard://ui/` | `app.cc` (`OnContextCreated`) |
| Core | chaque message : cadre principal + URL exacte d'une page connue, ≤ 16 Ko, JSON objet, liste blanche de commandes, clés exactes, types vérifiés | `ui_bridge.cc` |
| Vues de l'interface | impossible de quitter `gotthard://ui/`, pas de pop-up, pas de menu contextuel, pas de glisser-déposer | `ui_client.cc` |
| Pages | CSP stricte (`default-src 'none'`, aucun script en ligne, `connect-src 'none'`), aussi en en-tête HTTP | `*.html`, `ui_resources.cc` |
| Affichage | texte venant du web inséré avec `textContent` uniquement, jamais `innerHTML` | `ui/src/*.ts` |

Test effectué (étape 3) : une page web servie en local tente `gotthardQuery`, `cefQuery`, `fetch("gotthard://ui/…")`, un `<iframe>` vers l'interface et une navigation vers `gotthard://` : tout est bloqué.

## Format des messages

**Interface → core** (une requête par commande) :

| `cmd` | Champs | Effet |
|---|---|---|
| `subscribe` | `page`: `"toolbar"` \| `"palette"` | requête *persistante* : reçoit l'état et les événements |
| `new_tab`, `next_tab`, `prev_tab` | — | onglets |
| `close_tab`, `activate_tab` | `id`: entier | onglet donné |
| `navigate` | `input`: chaîne | le core décide : adresse http/https, recherche, ou refus (étape 4, `address_input.cc`) |
| `set_search_engine` | `id`: chaîne | moteur de la liste fixe (`search_engines.cc`), enregistré chiffré (voir [0002](0002-reglages-chiffres.md)) |
| `reload`, `back`, `forward` | — | onglet actif |
| `focus_address` | — | focus sur la barre d'adresse |
| `palette_close` / `palette_dismiss` | — | cache la palette (avec / sans rendre le focus à la page) |
| `quit` | — | ferme la fenêtre |

Toute commande lancée depuis la palette la referme.

**Core → interface** (réponses à `subscribe`) :

```json
{"type": "state", "state": {"tabs": [{"id": 1, "title": "…", "url": "…", "active": true}],
                            "searchEngine": "duckduckgo",
                            "searchEngines": [{"id": "duckduckgo", "name": "DuckDuckGo"}]}}
{"type": "focus_address"}
{"type": "palette_open"}
```

## Conséquences

- Ajouter une commande = la déclarer dans `ui/src/bridge.ts` (type), `ui/src/commands.ts` (palette) **et** dans la liste blanche de `UiBridge::Execute` (`core/ui_bridge.cc`).
- Le build demande Node.js et npm (TypeScript, version figée par `ui/package-lock.json`, dépendance de compilation uniquement).
- Les boutons bouclier et IA ne seront ajoutés qu'aux étapes 5 et 8, quand ils fonctionneront.
