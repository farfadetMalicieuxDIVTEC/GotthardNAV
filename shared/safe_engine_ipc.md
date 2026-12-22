# IPC core ↔ safe-engine

Référence du format des messages échangés entre le core (C++) et le safe-engine (`gotthard-safe.exe`, Rust).
Implémentations : `core/safe_engine_ipc.{h,cc}` et `safe-engine/src/ipc.rs`, qui doivent rester identiques.

## Transport

- Deux tubes anonymes : le core écrit sur l'**entrée standard** du moteur et lit sa **sortie standard**. Aucune autre poignée n'est transmise (voir [docs/0003](../docs/0003-safe-engine-sandbox.md)).
- **Protocole : version 1**, annoncée dans le message `ready`.

## Format d'un message

```
┌───────────────┬─────────────────┬──────────────┬────────────────────┐
│ taille JSON   │ taille binaire  │ JSON (UTF-8) │ données binaires   │
│ u32 LE        │ u32 LE          │ objet        │ (souvent absentes) │
└───────────────┴─────────────────┴──────────────┴────────────────────┘
```

- Le JSON est **toujours un objet** avec un champ `"type"` (chaîne).
- Les données binaires ne sont acceptées que pour les types qui l'indiquent ci-dessous.

### Limites (vérifiées avant toute allocation)

| | Limite |
|---|---|
| JSON | 2 octets à 64 Kio |
| Binaire core → moteur | 5 Mio (le HTML d'une page) |
| Binaire moteur → core | 64 Mio (une image 4096 × 4096 en BGRA) |

### Règles

- **Champs exacts** : un message contient exactement les champs listés, du bon type. Un champ en trop est une erreur.
- **Type inconnu = erreur.** Il n'est jamais ignoré en silence.
- **Le moteur s'arrête à la première erreur** (code de sortie `2`). Le core, lui, tue le moteur s'il reçoit un message invalide.
- Si le core ferme le tube, le moteur s'arrête proprement (code `0`).
- **Le moteur n'envoie jamais de commande au core**, seulement des événements et des données. Le core décide toujours.

## Messages

### Core → moteur

| `type` | Champs | Binaire | Effet |
|---|---|---|---|
| `ping` | `id` : entier ≥ 0 | non | le moteur répond `pong` avec le même `id` |
| `load` | `snapshot` : booléen | **oui** : le HTML (≤ 5 Mio, UTF-8 ou Latin-1) | remplace la page ; réponse `loaded`. `snapshot` = `true` : copie du DOM de la vue normale (mode lecture, voir [docs/0004](../docs/0004-mode-lecture.md)), le contenu de `<noscript>` est masqué ; `false` : page retéléchargée (mode sûr) |
| `render` | `width`, `height` : 1–4096 (pixels) ; `scroll_y` : 0–10 000 000 (pixels CSS) ; `scale` : 50–400 (pourcents) | non | dessine la zone visible ; réponse `frame` |
| `click` | `x`, `y` : 0–100 000 (pixels CSS, dans la zone visible) | non | si un lien est là : `navigate_request` ; sinon aucune réponse |
| `shutdown` | — | non | arrêt propre |

`render` et `click` avant le premier `load` sont des erreurs.

### Moteur → core

| `type` | Champs | Binaire | Sens |
|---|---|---|---|
| `ready` | `protocol` : entier | non | le moteur est prêt (premier message) |
| `pong` | `id` : entier | non | réponse à `ping` |
| `loaded` | `title` : chaîne (≤ 512 caractères, **venant du web**) | non | page analysée |
| `frame` | `width`, `height` (pixels), `scroll_y` (défilement réellement appliqué), `document_height` (pixels CSS) | **oui** : `width × height × 4` octets, BGRA, ligne par ligne de haut en bas | image de la zone visible |
| `navigate_request` | `href` : chaîne (≤ 8 Kio, **telle qu'écrite dans la page**) | non | l'utilisateur a cliqué sur un lien |

**`navigate_request` n'est qu'une demande.** Le core résout le lien par rapport à l'adresse de la page (`CefResolveURL`), n'accepte que http/https (`IsAllowedWebUrl`), puis décide de charger la page ou non. Le titre et le lien sont des **données venant du web** : jamais insérés dans l'interface autrement qu'en texte brut.
