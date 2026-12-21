# 0002 — Réglages chiffrés avec DPAPI

- **Statut :** accepté (étape 4)
- **Date :** 2026-12-21

## Contexte

L'étape 4 introduit le premier réglage enregistré : le moteur de recherche. CLAUDE.md exige que les données locales soient **chiffrées au repos**, et interdit toute crypto maison. Il faut donc un format de stockage dès maintenant, réutilisable pour les réglages suivants (mode protégé, choix par site, etc.).

## Décision

1. **Un fichier** : `%LOCALAPPDATA%\gotthard\Profile\settings.dat`.
2. **Contenu** : JSON `{"version": 1, "search_engine": "duckduckgo"}`, lu et écrit avec l'analyseur JSON de CEF.
3. **Chiffrement : DPAPI** (`CryptProtectData` / `CryptUnprotectData`, Windows, `crypt32.lib`).
   - Clé gérée par Windows, liée au compte de l'utilisateur : rien à stocker, rien à inventer.
   - Une « entropie » propre à gotthard (`gotthard-settings-v1`) est ajoutée. Ce n'est **pas** un secret : elle évite seulement qu'un autre programme déchiffre le fichier par erreur.
   - `CRYPTPROTECT_UI_FORBIDDEN` : jamais de fenêtre Windows.
4. **Écriture atomique** : fichier `.tmp`, puis `MoveFileExW(REPLACE_EXISTING | WRITE_THROUGH)`. Une coupure de courant laisse l'ancien ou le nouveau fichier, jamais un fichier à moitié écrit.
5. **Lecture prudente** :
   - taille limitée à 1 Mio ;
   - fichier absent, illisible, modifié ou copié depuis un autre compte → réglages par défaut, **sans écraser le fichier** ;
   - après déchiffrement, chaque champ est revérifié (type, version, identifiant de moteur connu).
6. **Thread** : uniquement le thread UI de CEF (chargement dans `App::OnContextInitialized`).

Code : `core/settings.{h,cc}` (zones marquées `// SECURITY:`).

## Ce que DPAPI protège, et ce qu'il ne protège pas

| Situation | Protégé ? |
|---|---|
| Fichier copié sur une clé USB / un autre PC | oui |
| Autre compte Windows sur le même PC | oui |
| Sauvegarde cloud du dossier `AppData` | oui (illisible sans le compte) |
| Programme malveillant lancé **sous le même compte** | **non** : il peut appeler DPAPI comme nous |
| Modification du fichier | détectée (le déchiffrement échoue → valeurs par défaut) |

C'est la protection standard des navigateurs et applications Windows pour ce type de données. Les clés d'API de l'étape 9 iront, elles, dans le trousseau Windows (Credential Manager), comme prévu dans CLAUDE.md.

## Conséquences

- **Windows uniquement** pour l'instant. Pour macOS / Linux : Keychain / libsecret pour une clé, à décider au moment du portage.
- Ajouter un réglage = un champ dans `Settings`, `ToJson`, `FromJson` (avec validation). Si le format change de manière incompatible, incrémenter `kSettingsVersion`.
- Pas de moteur de recherche personnalisé : la liste est fixe (`core/search_engines.cc`), toutes les URL sont en https, Google n'en fait pas partie.
