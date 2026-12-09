# Open Solar Energy

**Alternative open-source à PVGIS** — dimensionnement et simulation de systèmes photovoltaïques, 100 % local, sans serveur, sans inscription.

## [poisson48.github.io/open_solar_energy](https://poisson48.github.io/open_solar_energy/)

> Inspiré de [PVGIS (JRC / Commission Européenne)](https://re.jrc.ec.europa.eu/pvg_tools/fr/)

[![Dernière release](https://img.shields.io/github/v/release/Poisson48/open_solar_energy?label=version&color=f59e0b)](https://github.com/Poisson48/open_solar_energy/releases/latest)
[![CI](https://github.com/Poisson48/open_solar_energy/actions/workflows/ci.yml/badge.svg)](https://github.com/Poisson48/open_solar_energy/actions/workflows/ci.yml)
[![Téléchargements](https://img.shields.io/github/downloads/Poisson48/open_solar_energy/total?color=10b981)](https://github.com/Poisson48/open_solar_energy/releases/latest)
[![Licence MIT](https://img.shields.io/badge/licence-MIT-blue)](LICENSE)
[![Site web](https://img.shields.io/badge/site-GitHub%20Pages-0f172a)](https://poisson48.github.io/open_solar_energy/)

---

## Téléchargement

Téléchargez la dernière version — **[⬇️ Releases](https://github.com/Poisson48/open_solar_energy/releases/latest)** :

| Plateforme | Fichier | Installation |
|---|---|---|
| **PC / Linux** (x86-64) | `OpenSolarEnergy-*-x86_64.AppImage` | `chmod +x OpenSolarEnergy-*.AppImage && ./OpenSolarEnergy-*.AppImage` |
| **Android** (arm64) | `opensolarenergy-*-arm64.apk` | Ouvrir l’APK sur le téléphone (autoriser l’installation), ou `adb install -r opensolarenergy-*-arm64.apk` |

L’AppImage embarque Qt Quick (interface native QML) : un fichier, aucune dépendance système à installer.
L’APK est signé avec la clé de publication du projet — les versions suivantes s’installent **par-dessus**, et l’app vous les propose d’elle-même (téléchargement + installation).

| Autre | Notes |
|---|---|
| Site / landing | [GitHub Pages](https://poisson48.github.io/open_solar_energy/) — liens de téléchargement |
| Dev local | `cmake -S . -B build && cmake --build build && ./build/src/opensolarenergy` |

**Mises à jour**
- Bouton **↻ Mises à jour** sur le hub projets (écran d’accueil) pour vérifier à la demande.
- **Android** : détection → téléchargement APK → installation in-app.
- **PC / Linux** : détection d’une version plus récente → téléchargement / installation AppImage.

> L’ancienne UI web est archivée dans `docs/legacy-web/` (hors produit).

---

## Fonctionnalités

### Calcul solaire
- Transposition **HDKR** anisotrope (Hay-Davies-Klucher-Reindl 1990) — GHI → irradiation sur plan incliné
- Intégration numérique Rb (Braun & Mitchell) valide pour tout azimut
- Corrélation d’Erbs pour estimer DHI depuis GHI
- Production PV mensuelle avec correction thermique NOCT (IEC 61215) et durée d’ensoleillement réelle
- Optimisation automatique inclinaison + azimut (brute-force 91×13 combinaisons)
- Températures de cellule, Performance Ratio, facteur de capacité
- Payback actualisé (+3 %/an hausse électricité, dégradation 0,5 %/an), VAN 25 ans, LCOE

### Dimensionnement réseau (depuis facture EDF)
- Saisie des 12 kWh mensuels ou **import CSV / ZIP Enedis** (export espace client)
- Formats supportés : journalier Wh, mensuel kWh, HP/HC, données 30 min
- Détection automatique du séparateur, de l’encodage (UTF-8/ISO-8859-1) et de l’unité
- Balayage discret 0,1 kWc → recommandation selon 3 stratégies :
  - Retour sur investissement optimal
  - Autoconsommation maximale
  - Couverture cible (% de la facture)
- Calcul des économies sur facture (tarif Base ou HP/HC), du surplus injecté, du ROI
- Courbes ROI, flux énergétiques mensuels, bilan annuel

### Dimensionnement hors réseau (autonomie batterie)
- **Import Enedis direct** depuis l’onglet Hors réseau (ZIP ou CSV, même format que réseau)
- Simulation **horaire** (24 h) si données Enedis 30 min disponibles, journalière sinon
- SOC porté d’un mois à l’autre sur 12 mois (bilan annuel réaliste)
- Recommandation : moins cher satisfaisant à la fois le taux de couverture cible **et** le budget jours-déficit (≤ 10 % des jours/an)
- Recherche optimale sur grille Ppeak × C_batterie (jusqu’à 450 combinaisons)
- **6 technologies batterie** (prix HT pro) :

| Technologie | DoD | η | Cycles | Coût |
|---|---|---|---|---|
| LFP (Lithium Fer Phosphate) | 80 % | 97 % | 3 000 | 400 €/kWh |
| LFP DIY CATL/EVE | 90 % | 97 % | 3 000 | 100 €/kWh + BMS 200 € |
| AGM plomb carbone | 50 % | 85 % | 600 | 120 €/kWh |
| NMC Nissan Leaf (recond.) | 80 % | 96 % | 800 | 45 €/kWh + BMS 150 € |
| NMC Renault Zoé (recond.) | 80 % | 96 % | 900 | 50 €/kWh + BMS 150 € |
| NMC Tesla (recond.) | 85 % | 97 % | 1 000 | 65 €/kWh + BMS 200 € |

- Capacité batterie **saisie par l’utilisateur** (kWh brut) ; type = paramètres DoD / η / coût
- Matrice de couverture (heatmap PV × batterie), jours de déficit, surplus mensuel

### Rapport d'étude
- Onglet **Rapport** dédié : aperçu du projet, production prévisionnelle, analyse financière, configuration du système, bilan énergétique, diagramme des pertes, émissions de CO₂, annexe PVGIS et méthodologie
- **Infos client** (nom, adresse, téléphone, email) pré-remplies dans le rapport
- Aperçu instantané du PDF + **export PDF** (mise en page A4)
- Le devis et les conditions commerciales relèvent de l'installateur (hors application)

### Données météo
- **Import Open-Meteo** : API gratuite, CORS natif, moyenne 2020–2023
- **Import PVGIS** : via proxy CORS ou fichier JSON manuel
- Jeu de démo embarqué : Paris, Toulouse, Nice, Bordeaux
- Carte Leaflet interactive (clic ou glissé pour placer le site)

### Gestion de projets
- **Hub au démarrage** : liste des projets (démo incluse), **sans ouverture automatique**
- **Recherche** : filtre par nom de projet, client, localisation ou date
- **Infos client** saisies à la création (nom, adresse, téléphone, email) — pré-remplies dans le rapport
- **Projet démo complet** : Enedis 30 min synthétique cohérent, HP/HC, rapport, hors-réseau
- **Export fichier** : chaque projet exportable en `.json` / `.zip` (avec Enedis 30 min)
- Sauvegarde locale (localStorage), pas de serveur requis
- Capture de 60+ champs de formulaire + localisation + météo + rapport
- Clonage pour comparer plusieurs scénarios (orientation, technologie batterie, surface…)
- Export / import JSON (partage entre machines)
- **Sync USB PC ↔ téléphone** : boutons Envoyer / Récupérer, sélection granulaire (ex. diagramme solaire seul), dossier `Documents/OpenSolarEnergy/sync/` (MTP) ; Bluetooth prévu ensuite
- Raccourci `Ctrl+S` pour sauvegarder

### Analyse horaire
- Profil consommation heure par heure sur une journée typique
- Source : données Enedis 30 min importées, ou profil synthétique résidentiel
- Simulation batterie avec SoC, taux d’autoconsommation, couverture
- Graphiques : production PV vs consommation, SoC batterie, tableau horaire

### Catalogues batteries
- **Catalogue EVShop : 80 références** embarquées : modules 24/48 V, modules HT, packs 350–800 V
- **Catalogue rack 19" / empilable : 20 références** LiFePO4 48 V (15S) et 51,2 V (16S), avec règles de dimensionnement (courant DC, baie, busbar), compatibilité Victron et sourcing professionnel (Rexel prioritaire, prix entreprise HT ; voir §3 de la doc)
- Recherche par marque, tension, configuration, source, usage ; fiche détaillée avec chargeur, onduleur, BMS et protections
- **Compatibilité panneau / onduleur / batterie** : stringing, plage MPPT, ratio DC/AC, tension et chimie batterie ; les choix incompatibles restent possibles avec un avertissement explicite (pas de blocage)
- Données et guides complets : [`docs/CATALOGUE-BATTERIES-EVSHOP.md`](docs/CATALOGUE-BATTERIES-EVSHOP.md) · [`docs/CATALOGUE-BATTERIES-RACK-48V.md`](docs/CATALOGUE-BATTERIES-RACK-48V.md)

### Recommandation onduleurs
- Catalogue simplifié de 13 modèles (Fronius, SMA, Huawei, Solis, Growatt, GoodWe, Victron, Enphase, APsystems)
- Types : string monophasé/triphasé, hybride (avec batterie), micro-onduleurs
- Filtrage par ratio PV/onduleur, compatibilité batterie, nombre de phases
- Calcul câblage optimal (chaînes MPPT) en fonction de Voc/Isc des panneaux

---

## Démarrage rapide

### Option A — AppImage Linux (recommandé, v2.0+)

1. Télécharger `OpenSolarEnergy-*-x86_64.AppImage` depuis les [releases](https://github.com/Poisson48/open_solar_energy/releases/latest)
2. Lancer :

```bash
chmod +x OpenSolarEnergy-*.AppImage
./OpenSolarEnergy-*.AppImage
```

### Option B — Android

Installer `opensolarenergy-*-arm64.apk` depuis la [release](https://github.com/Poisson48/open_solar_energy/releases/latest).
Les mises à jour suivantes sont proposées **dans l’app**.

### Option C — Navigateur (sans installation)

```bash
git clone https://github.com/Poisson48/open_solar_energy.git
cd open_solar_energy
```

| OS | Commande |
|---|---|
| Linux / macOS | `./serve.sh` |
| Windows | double-clic sur `serve.bat` |
| Tout OS | `python3 -m http.server 8080` → http://localhost:8080 |

> Aucune dépendance à installer pour le mode navigateur. Leaflet et Chart.js sont chargés depuis CDN.

---

## Build & publication

### Prérequis desktop (Qt 6.8)

- Qt 6.8+ avec modules **WebEngine** (ou WebView), Quick, QuickControls2, Network
- CMake ≥ 3.24, Ninja, compilateur C++20

```bash
cmake -S . -B build -G Ninja -DCMAKE_PREFIX_PATH="$HOME/Qt/6.8.2/gcc_64"
cmake --build build --target opensolarenergy
# Binaire : build/src/opensolarenergy

# AppImage local
VERSION_NAME=2.0.6 QT_ROOT="$HOME/Qt/6.8.2/gcc_64" bash scripts/build-appimage.sh
```

### Android (arm64)

```bash
# Une fois : SDK/NDK + Qt Android (voir scripts/)
VERSION_NAME=2.0.6 VERSION_CODE=206 bash scripts/build-android.sh
# → opensolarenergy-arm64.apk (signé debug, ou release si ANDROID_KEYSTORE_B64 est défini)
```

### Publier une version

```bash
git tag -a v2.0.6 -m "Notes affichées dans l’app avant MAJ" && git push origin v2.0.6
```

Le workflow **Release** construit l’APK Android **et** l’AppImage Linux Qt, puis les publie sur GitHub Releases.
Le message du tag (partie avant `---`) devient le changelog affiché dans l’app.

Les publications exigent deux signatures :
- L’APK est signé avec le keystore Android historique (`ANDROID_KEYSTORE_B64`, `ANDROID_KEY_ALIAS`, `ANDROID_KEYSTORE_PASS`). Ne pas le remplacer : Android exige le même certificat pour une mise à jour sans désinstallation. Avec ADB, utiliser `adb install -r`, jamais `adb uninstall` ni `pm clear` pour contourner un refus.
- Chaque paquet (APK et AppImage) est accompagné d’un fichier `.sig` Ed25519. Le workflow **Release** signe avec le secret `OSE_UPDATE_SIGNING_KEY` et vérifie contre la [clé publique intégrée](packaging/update-public-key.pem). Conserver une sauvegarde hors ligne de la clé privée ; elle ne doit jamais être committée.

Vérifier manuellement un téléchargement avec le [script de vérification](scripts/update-signature.sh) et le fichier `.sig` placé à côté du paquet : `bash scripts/update-signature.sh verify VERSION PAQUET` (version sans `v`). À partir du premier build intégrant la clé publique, l’app refuse toute mise à jour sans signature valide. Les versions antérieures n’effectuent pas cette vérification elles-mêmes.

### Tests

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j"$(nproc)"
ctest --test-dir build --output-on-failure
bash scripts/validate-app.sh
```

---

## Architecture

À partir de **v2.1 (beta)**, l’app native (Linux / Android) est **100 % Qt Quick (QML) + C++** — plus de WebEngine / WebView. L’ancienne UI HTML/JS est archivée dans `docs/legacy-web/`. Le site GitHub Pages (`docs/`) reste une landing de téléchargement.

```
open_solar_energy/
├── src/
│   ├── app/           main, AppController, Updater, Platform, Theme
│   ├── core/          solar_math, sizing, offgrid, finance, cable, enedis, inverter
│   ├── persist/       ProjectStore, SnapshotHistory, PdfExport
│   ├── net/           WeatherClient (Open-Meteo), NewsClient
│   └── qml/           Hub, barre projet, onglets, dialogs
├── packaging/         Icônes
├── data/              Données embarquées + catalogues EVShop / Rexel / rack 48 V
├── docs/              Landing Pages + legacy-web/
│   ├── CATALOGUE-BATTERIES-EVSHOP.md   Catalogue 80 batteries EVShop + choix chargeur/onduleur
│   └── CATALOGUE-BATTERIES-RACK-48V.md Catalogue 20 batteries rack/empilables + règles + sourcing pro
├── android/           Manifest + Platform.java
├── scripts/           build, validate, scrapers catalogues EVShop / Rexel, rendu catalogue rack
├── tests/core/        Qt Test (math / câbles / finance)
└── .github/workflows/ CI + Release (APK + AppImage)
```

### Modèles de calcul

| Étape | Modèle |
|---|---|
| Irradiation inclinée | HDKR anisotrope (Hay-Davies-Klucher-Reindl 1990) |
| Fraction diffuse | Corrélation d’Erbs 1982 |
| Température cellule | NOCT IEC 61215 : `Tc = Tamb + (NOCT-20) × G/800` |
| Production mensuelle | `E = H_tilt × Ppeak × PR_système × PR_température` |
| PR température | `1 + γ × max(0, Tc-25)` avec γ = −0,45 %/°C (Si cristallin) |
| ROI | `Coût / (Économies_annuelles + Revenus_injection)` |

---

## Mise à jour des catalogues

Les deux catalogues embarqués peuvent être rafraîchis par scraping, sans écraser les données curatées :

```bash
# Les deux catalogues
python3 scripts/update_all_catalogs.py --dry-run
python3 scripts/update_all_catalogs.py

# Batteries EVShop seulement
python3 scripts/update_evshop_battery_catalog.py --dry-run

# Matériel Rexel seulement (panneaux + onduleurs)
python3 scripts/update_rexel_catalog.py --dry-run

# Test rapide Rexel sur 2 panneaux
python3 scripts/update_rexel_catalog.py --dry-run --limit 2 --only panels
```

- **EVShop** : met à jour prix, prix barré, stock, nom et URL ; ajoute les nouvelles références dans `À qualifier` ; marque les disparues `active: false` ; régénère `docs/CATALOGUE-BATTERIES-EVSHOP.md` et `data/evshop_batteries/catalog.csv`.
- **Rexel** : fusionne par SKU dans `data/rexel_catalog/catalog.json`, préserve `notes`, `datasheetLocal`, `seeded` et les champs locaux, ajoute les nouveaux produits et marque les disparus `active: false`.
- **Fiches PDF onduleurs Rexel** : `python3 scripts/download_rexel_inverter_datasheets.py --resolve-missing` télécharge les PDF dans `data/rexel_catalog/pdfs/` et met à jour l'index `inverter_datasheets.csv`.
- **Caractéristiques électriques onduleurs** : `nice -n 19 ionice -c 3 python3 scripts/enrich_rexel_inverter_specs.py` remplit Vmax, plage MPPT, Imax, nombre de MPPT et plage batterie depuis les attributs Rexel et les PDF. Les deux scripts sont volontairement séparés pour ne pas saturer le PC.
- **Catalogue rack 48 V** : curaté à la main (specs constructeur + offres pro), il n'est pas scrapé. Après édition de `data/rack_batteries/catalog.json` : `python3 scripts/render_rack_battery_catalog.py` régénère `docs/CATALOGUE-BATTERIES-RACK-48V.md` et le CSV ; `--check` valide le JSON et vérifie que les sorties sont à jour (utilisé en CI).
- Un scan partiel (`--limit` / `--only`) ne désactive jamais le reste du catalogue.
- Les fonctions réutilisables sont dans `scripts/update_evshop_battery_catalog.py` (`scrape_evshop_batteries`, `update_evshop_catalog`), `scripts/update_rexel_catalog.py` (`scrape_rexel_catalog`, `update_rexel_catalog`) et `scripts/update_all_catalogs.py` (`update_all`).

---

## Utilisation

### 1 — Choisir le lieu
Cliquer sur la carte ou utiliser les presets (Paris, Toulouse, Nice, Bordeaux).
Pour un site réel, importer les données météo via **« Importer météo (Open-Meteo) »**.

### 2a — Dimensionnement réseau
1. Onglet **Dimensionnement**
2. Saisir les kWh mensuels **ou** importer CSV / ZIP Enedis
3. Renseigner les paramètres toiture (inclinaison, azimut — auto disponible)
4. Choisir la stratégie (ROI optimal, autoconsommation max, couverture %)
5. **Dimensionner** → résultats + graphiques + tableau mensuel

### 2b — Dimensionnement hors réseau
1. Onglet **Hors réseau**
2. Importer Enedis (ZIP/CSV) **ou** saisir la conso journalière
3. Choisir la technologie batterie et le taux de couverture
4. **Dimensionner** → système optimal (PV + batterie, coût, jours de déficit)

### 3 — Sauvegarder / Cloner
- `Ctrl+S` ou bouton **Sauvegarder** dans le header
- **Projets** → Charger / Cloner / Exporter

---

## Historique des versions

| Version | Changements |
|---|---|
| **2.0.6** | Écran projets unique (accueil = bouton Projets), plus de double fenêtre |
| **2.0.5** | Scripts locaux sans `?v=` (défense en profondeur), hub HTML dès le chargement |
| **2.0.4** | Fix serveur web embarqué (`?v=` → 404) : hub + boutons projet fonctionnent sur Android |
| **2.0.3** | Hub plein écran, emojis Android figés, logo adaptive, suppression Electron (Qt only), correctifs MAJ |
| **2.0.2** | Hub projets au démarrage (liste + recherche nom/client/lieu/date), bouton vérifier les MAJ, capacité batterie saisie manuellement |
| **2.0.1** | Logo Android/PC, projet démo complet (Enedis 30 min synthétique cohérent HP/HC, devis, panneaux) |
| **2.0.0** | Port Qt natif (Linux AppImage + Android APK), mises à jour auto via GitHub Releases, corrections P0 (import Enedis ZIP 30 min, production hors-réseau, câblage onduleur), tests math unitaires |
| **1.8.x** | Anciennes releases desktop (remplacées par Qt depuis v2.0) |
| **1.7.0** | Repasse physique et financière : Rb numérique (Braun & Mitchell), HDKR anisotrope, NOCT avec durée réelle, hourlyIrradiance exact, payback actualisé, VAN 25 ans, LCOE |
| **1.6.1** | Script `serve.sh` (Python, port libre, ouverture navigateur) |
| **1.6.0** | Hors-réseau : import Enedis, simulation horaire 30 min, SOC mensuel, recommandation coût+jours-déficit |
| **1.5.0** | Refactoring multi-fichiers, modal démarrage, analyse horaire, recommandation onduleurs |
| **1.4.0** | Module devis professionnel |
| **1.3.0** | Gestion de projets (save/load/clone/export/import JSON) |
| **1.2.0** | Import CSV Enedis multi-format, optimisation tilt+azimut |
| **1.1.0** | Lien EDF→offgrid, batteries DIY VE |
| **1.0.0** | Base : carte, onglets, calcul PV réseau / hors réseau |

---

## Feuille de route

Voir [TODO.md](TODO.md) pour le détail.

- [ ] Rapport PDF complet (jsPDF)
- [ ] Mode sombre
- [ ] TMY Open-Meteo (année météo typique)
- [ ] Tracker solaire 1/2 axes
- [ ] Internationalisation EN
- [ ] Binaire Windows natif (Qt)
- [x] Shell Qt + APK Android + AppImage Linux
- [x] Mises à jour in-app (Android) / lien Release (desktop)
- [x] Tests unitaires algorithmes solaires

---

## Licence

MIT — libre d’utilisation, modification et redistribution.

Basé sur Qt 6 (LGPL) pour les binaires natifs v2+.
