# 0005 — Aucune connexion au démarrage

- **Statut :** accepté (point ouvert de l'étape 1), à confirmer sous Windows
- **Date :** 2026-12-23

## Contexte

CLAUDE.md exige « aucun appel réseau non demandé par l'utilisateur ». Or Chromium contacte Google de lui-même, dès le lancement puis pendant la navigation. Mesuré avec CEF 158, sous Linux, avec le vrai code du core.

## Décision

Chaque connexion est coupée par un réglage prévu par Chromium, sans toucher à `third_party/` :

| Connexion | Quand | Réglage | Ce qu'on perd |
|---|---|---|---|
| `clients2.google.com` : horloge, en clair | démarrage | `NetworkTimeServiceQuerying` | la vérification de l'heure du PC quand un certificat paraît expiré |
| `www.google.com/async/folae` : « mode IA » | démarrage | `AimEnabled` | rien |
| `www.google.com` : connexion d'avance au moteur de recherche interne de Chromium, gardée ouverte | démarrage, puis chaque page | `PreconnectToSearch` | rien, gotthard n'utilise pas ce moteur |
| `redirector.gvt1.com` : dictionnaire du correcteur | démarrage ou premier texte tapé | `browser.enable_spellchecking`, `spellcheck.dictionary`, `spellcheck.dictionaries` | la correction orthographique dans les pages |
| serveur DNS du système : test du DNS chiffré | 5 s après le lancement | `dns_over_https.mode` | le nom du premier site ouvert passe en clair |
| `content-autofill.googleapis.com` : empreinte des formulaires, calculée avec l'adresse du site | page avec un champ | `AutofillServerCommunication` | l'aide de Google pour deviner le type des champs |
| `passwordsleakcheck-pa.googleapis.com` : mot de passe fuité ? | connexion à un compte | `profile.password_manager_leak_detection` | l'alerte « ce mot de passe a fuité » |

1. **Fonctionnalités** (noms en `CamelCase`) : liste `kDisabledFeatures` dans `core/app.cc`. CEF utilise déjà `disable-features` : on complète sa liste, on ne la remplace pas.
2. **Préférences** (noms avec des points) : `core/privacy_prefs.cc`. Deux d'entre elles sont imposées à chaque lancement, car changer leur valeur par défaut ne suffit pas : Chromium enregistre une langue dans `spellcheck.dictionaries`, et remet lui-même le mode du DNS.
3. **DNS chiffré** : coupé au lancement, puis remis dès qu'un onglet ouvre autre chose que la page vide (`EnableSecureDns()`, appelé par `Client::OnBeforeBrowse`). Le laisser toujours coupé serait plus simple, mais tous les noms de sites passeraient en clair.

## Mesures

Sous Linux, dans un réseau isolé avec un faux Internet, en comparant le journal de Chromium et tous les paquets émis (tcpdump) :

- **Démarrage, sans rien toucher** : aucun paquet en 31 secondes (profil neuf, profil existant, relance après navigation, détection automatique de proxy).
- **Navigation** (page, texte tapé, recherche, nouvel onglet, connexion à un compte, lien ou fichier déposé dans la fenêtre) : seulement les sites ouverts et le serveur DNS.
- **Première page** ouverte entre 1,6 et 6,4 secondes après le lancement : 12 réussites sur 12.
- **Windows : pas encore mesuré.**

## Refaire la mesure sous Windows

À faire une première fois, puis **à chaque mise à jour de CEF** : si Chromium renomme une fonctionnalité, l'ancien nom est ignoré sans aucune erreur.

1. Ajouter provisoirement cette ligne à la fin de `App::OnBeforeCommandLineProcessing` (`core/app.cc`) :

   ```cpp
   command_line->AppendSwitch("log-net-log");
   ```

2. Compiler, lancer gotthard, attendre 30 secondes **sans rien toucher**, puis fermer la fenêtre.
3. Dans PowerShell, afficher les adresses contactées. **Rien ne doit s'afficher** :

   ```powershell
   Select-String -Path "$env:LOCALAPPDATA\gotthard\Profile\netlog.json" -Pattern '"(?:url|host)":"(https?://[^/"]+)' -AllMatches | ForEach-Object { $_.Matches } | ForEach-Object { $_.Groups[1].Value } | Sort-Object -Unique
   ```

4. Relancer gotthard, ouvrir une page avec un champ, y taper quelques mots, faire une recherche, fermer, puis relancer la commande. Seuls doivent s'afficher les sites ouverts et ce qu'ils chargent, le serveur DNS (ex. `https://dns.google`) et parfois `http://wpad` (voir plus bas).
5. Retirer la ligne ajoutée et supprimer `netlog.json` : il contient les adresses visitées.

## Limites

- `http://wpad` : si Windows est réglé pour « détecter automatiquement les paramètres » de proxy, Chromium cherche ce serveur sur le réseau local à la première page ouverte. C'est un réglage de l'utilisateur, on n'y touche pas.
- Une page ouverte sans passer par un onglet Blink ne remet pas le DNS chiffré. Ce cas n'existe pas aujourd'hui. Le mode protégé (étape 7), s'il ouvre un site directement dans le safe-engine, devra appeler `EnableSecureDns()`.
- Si Chromium refuse une préférence, l'erreur est écrite dans `%LOCALAPPDATA%\gotthard\Profile\gotthard.log`.
