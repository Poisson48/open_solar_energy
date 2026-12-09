# Catalogue batteries rack 19" & empilables 48 V / 51,2 V — 20 références

**Base de données technique, règles de dimensionnement et sourcing professionnel des batteries LiFePO4 basse tension au format rack 19" ou empilable.**

- **Source technique :** base fournie le 2026-12-08 — archive [`base_de_donnees_batteries_rack_48v_regles_metier.md`](../data/rack_batteries/source/base_de_donnees_batteries_rack_48v_regles_metier.md) (sha256 `01de7505fe0c1ed702a2042190ba814d1cc4cd5aeb8abca184923002b6b4bd8d`)
- **Données structurées :** [`catalog.json`](../data/rack_batteries/catalog.json) · [`catalog.csv`](../data/rack_batteries/catalog.csv)
- **Prix :** entreprise **HT**, hors transport ADR, hors options et hors pose (voir §3). Un prix public TTC éventuel est signalé `TTC` et ne vaut pas offre pro.
- **Génération :** `python3 scripts/render_rack_battery_catalog.py` — `--check` valide le JSON et vérifie que ce document et le CSV sont à jour.
- **Catalogue complémentaire :** [catalogue batteries EVShop (80 références)](CATALOGUE-BATTERIES-EVSHOP.md).

> ⚠️ Document généré depuis `catalog.json` : ne pas éditer à la main. Les prix et disponibilités doivent être revalidés auprès du fournisseur avant commande. Aucun produit n'a été testé physiquement.

## 0. En un coup d'œil

- **20 références** : 6 en topologie **15S (48,0 V)** et 14 en **16S (51,2 V)** ; 17 modules rack 19", les autres empilables ou en armoire.
- **Capacités :** de 2,40 kWh à 16,10 kWh bruts ; module le plus profond : GP-SR1-PC300 (680 mm).
- **Topologies strictement séparées :** un module 15S et un module 16S ne doivent jamais partager le même bus DC.
- **Deux contraintes dimensionnantes** au-delà de la capacité : le **courant continu** (≥ 112 A pour un onduleur 5 kVA) et la **profondeur de baie** (≤ 500 mm pour une baie 600 mm, sinon 800 mm).
- **Sourcing :** 12/20 références ont au moins une offre chiffrée (3 avec un prix HT entreprise) ; 6 restent à sourcer. Rexel ne référence aucune des 20 marques en propre (§3.2).

### 0.1 Règles de choix rapides

| Besoin | Références à regarder en premier | Pourquoi |
|---|---|---|
| Baie 600 mm standard | Pylontech US2000C / US3000C / US5000, Dyness B4850 / B3 | Profondeur ≤ 500 mm, check mécanique immédiat. |
| Meilleur courant pour 5 kVA | Pylontech US5000 (80 A), ZYC SIMPO 5000 (100 A), Pytes E-Box (100 A), Gobel PC200/PC300 (150/200 A) | Nombre de modules nécessaire réduit (règle §2.2). |
| Meilleur ratio utile / brut | Pylontech US2000C/US3000C/US5000 et ZYC SIMPO 5000 (DOD 95 %) | 4,56–4,86 kWh utiles pour un module 5 kWh. |
| Écosystème Victron certifié | Pylontech, Pytes, BYD (Type A) | Câble VE.Can → CAN-bus BMS Type A + DVCC documenté. |
| Très grosse capacité en rack | Gobel GP-SR1-PC200 / PC300 (capacités à confirmer, §1.3), BYD Battery-Box LVL 15.4 (15,36 kWh) | Baie 800 mm et soutien mécanique latéral obligatoires. |
| Site froid / non chauffé | Pytes V5 / V5° (chauffante) | Self-heating intégré. |

## 1. Spécifications techniques

### 1.1 Caractéristiques électriques

| Marque | Modèle | Topo. | Tension | Capacité | kWh brut | DOD | kWh utiles | I charge max | I décharge max | I crête | Parallèle max | Bus |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Pylontech | **US2000C** | 15S | 48,0 V | 50 Ah | 2,40 | 95 % | 2,28 | 25 A | 25 A | 50 A (15 s) | 16 | CAN / RS485 |
| Pylontech | **US3000C** | 15S | 48,0 V | 74 Ah | 3,55 | 95 % | 3,37 | 37 A | 37 A | 74 A (15 s) | 16 | CAN / RS485 |
| Pylontech | **US5000** | 15S | 48,0 V | 100 Ah | 4,80 | 95 % | 4,56 | 75 A | 80 A | 100 A (15 s) | 16 | CAN / RS485 |
| Pylontech | **UP5000** | 15S | 48,0 V | 100 Ah | 4,80 | 90 % | 4,32 | 50 A | 50 A | 100 A (15 s) | 16 | CAN / RS485 |
| Pytes | **E-Box 48100R** | 16S | 51,2 V | 100 Ah | 5,12 | 90 % | 4,61 | 100 A | 100 A | 150 A (15 s) | 16 | CAN / RS485 |
| Pytes | **V5 / V5° (chauffante)** | 16S | 51,2 V | 100 Ah | 5,12 | 90 % | 4,61 | 100 A | 100 A | 150 A (15 s) | 16 | CAN / RS485 |
| Dyness | **B4850** | 15S | 48,0 V | 50 Ah | 2,40 | 95 % | 2,28 | 25 A | 25 A | 50 A (15 s) | 40 | CAN / RS485 |
| Dyness | **B3** | 15S | 48,0 V | 75 Ah | 3,60 | 95 % | 3,42 | 38 A | 38 A | 75 A (15 s) | 40 | CAN / RS485 |
| Dyness | **DL5.0C / DL5.0C Pro** | 16S | 51,2 V | 100 Ah | 5,12 | 90 % | 4,61 | 75 A | 100 A | 110 A (15 s) | 50 | CAN / RS485 |
| ZYC Energy | **SIMPO 5000** | 16S | 51,2 V | 100 Ah | 5,12 | 95 % | 4,86 | 100 A | 100 A | 120 A (15 s) | 16 | CAN / RS485 |
| Deye | **SE-G5.1 Pro-B** | 16S | 51,2 V | 100 Ah | 5,12 | 90 % | 4,61 | 50 A | 100 A | 150 A (120 s) | 64 | CAN / RS485 |
| Deye | **RW-M5.3-Pro** | 16S | 51,2 V | 104 Ah | 5,32 | 90 % | 4,79 | 50 A | 100 A | 150 A (120 s) | 32 | CAN / RS485 |
| BYD | **Battery-Box LVL 15.4** | 16S | 51,2 V | 300 Ah | 15,36 | 95 % | 14,59 | 250 A | 250 A | 375 A (5 s) | 64 | CAN |
| BYD | **Battery-Box Premium LVS** | 16S | 51,2 V | 75 Ah | 3,84 | 95 % | 3,65 | 65 A | 65 A | 90 A (5 s) | 64 | CAN |
| Freedom Won | **eTower 5kWh** | 16S | 52,0 V | 100 Ah | 5,20 | 90 % | 4,68 | 75 A | 100 A | 150 A (15 s) | 16 | CAN |
| BMZ | **Hyperion / ESS X** | 16S | 51,2 V | 100 Ah | 5,12 | 90 % | 4,61 | 50 A | 100 A | 120 A (15 s) | 16 | CAN |
| Felicity Solar | **LPBA48100-RM** | 16S | 51,2 V | 100 Ah | 5,12 | 90 % | 4,61 | 60 A | 80 A | 100 A (15 s) | 12 | CAN / RS485 |
| Basengreen | **BR-RM-48V100AH** | 16S | 51,2 V | 100 Ah | 5,12 | 90 % | 4,61 | 100 A | 100 A | 120 A (15 s) | 16 | CAN / RS485 |
| Gobel Power | **GP-SR1-PC200** | 16S | 51,2 V | 200 Ah | 10,24 | 90 % | 9,22 | 150 A | 150 A | 200 A (15 s) | 16 | CAN / RS485 |
| Gobel Power | **GP-SR1-PC300** | 16S | 51,2 V | 280–314 Ah | 14,30–16,10 | 90 % | 12,87–14,49 | 200 A | 200 A | 250 A (15 s) | 16 | CAN / RS485 |

### 1.2 Mécanique, baie et intégration

| Modèle | L × P × H (mm) | Hauteur | Masse | Profondeur baie min | Modules min 5 kVA (112 A) | Compatibilité Victron | Câble BMS-CAN |
|---|---|---|---|---|---|---|---|
| **US2000C** | 442 × 410 × 89 | 2,0 U | 22,5 kg | 510 mm | 5 | Officielle (Type A) | VE.Can to CAN-bus BMS Type A |
| **US3000C** | 442 × 410 × 132 | 3,0 U | 32,0 kg | 510 mm | 4 | Officielle (Type A) | VE.Can to CAN-bus BMS Type A |
| **US5000** | 442 × 420 × 161 | 3,6 U | 38,0 kg | 520 mm | 2 | Officielle (Type A) | VE.Can to CAN-bus BMS Type A |
| **UP5000** | 442 × 420 × 161 | 3,6 U | 39,7 kg | 520 mm | 3 | Officielle (Type A) | VE.Can to CAN-bus BMS Type A |
| **E-Box 48100R** | 440 × 620 × 117 | 2,6 U | 51,0 kg | 720 mm → baie 800 | 2 | Officielle (Type A) | VE.Can to CAN-bus BMS Type A |
| **V5 / V5° (chauffante)** | 440 × 530 × 140 | 3,1 U | 44,0 kg | 630 mm → baie 800 | 2 | Officielle (Type A) | VE.Can to CAN-bus BMS Type A |
| **B4850** | 480 × 360 × 90 | 2,0 U | 22,0 kg | 460 mm | 5 | Officielle | — |
| **B3** | 480 × 400 × 132 | 3,0 U | 30,0 kg | 500 mm | 3 | Officielle | — |
| **DL5.0C / DL5.0C Pro** | 558 × 545 × 150 | — | 54,0 kg | 645 mm → baie 800 | 2 | Officielle | — |
| **SIMPO 5000** | 440 × 480 × 134 | 3,0 U | 44,0 kg | 580 mm | 2 | Officielle | — |
| **SE-G5.1 Pro-B** | 440 × 540 × 133 | 3,0 U | 44,0 kg | 640 mm → baie 800 | 2 | Compatible CAN | — |
| **RW-M5.3-Pro** | 440 × 560 × 133 | 3,0 U | 45,0 kg | 660 mm → baie 800 | 2 | Compatible CAN | — |
| **Battery-Box LVL 15.4** | 500 × 575 × 650 | — | 164,0 kg | 675 mm → baie 800 | 1 | Officielle | — |
| **Battery-Box Premium LVS** | 650 × 298 × 233 | — | 45,0 kg | 398 mm | 2 | Officielle | — |
| **eTower 5kWh** | 442 × 485 × 175 | 4,0 U | 45,0 kg | 585 mm | 2 | Officielle | — |
| **Hyperion / ESS X** | 442 × 420 × 133 | 3,0 U | 43,0 kg | 520 mm | 2 | Officielle | — |
| **LPBA48100-RM** | 442 × 460 × 155 | 3,5 U | 43,0 kg | 560 mm | 2 | Compatible Pylontech | VE.Can to CAN-bus BMS Type A (à valider) |
| **BR-RM-48V100AH** | 442 × 480 × 133 | 3,0 U | 43,5 kg | 580 mm | 2 | Compatible Victron/Deye | — |
| **GP-SR1-PC200** | 442 × 580 × 222 | 5,0 U | 84,0 kg | 680 mm → baie 800 | 1 | Compatible Victron/Deye | — |
| **GP-SR1-PC300** | 442 × 680 × 266 | 6,0 U | 115,0 kg | 780 mm → baie 800 | 1 | Compatible Victron/Deye | — |

### 1.3 Vérifications terrain (écarts avec la base initiale)

- **LPBA48100-RM** — Relevé terrain 08/12/2026 : seule la variante LPBA48100-OL (IP65, non rack) est listée chez les revendeurs interrogés. La -RM rack 19" n'a pas été trouvée : ne pas substituer sans validation technique (encombrement et fixation différents).
- **GP-SR1-PC200** — Relevé terrain 08/12/2026 : le GP-SR1-PC200 est vendu 51,2 V / 280 Ah / 15 kWh (« PC200 » désigne le BMS 200 A, pas 200 Ah). La capacité 200 Ah / 10,24 kWh de la base technique initiale est à confirmer auprès du fabricant.
- **GP-SR1-PC300** — Relevé terrain 08/12/2026 : la référence est vendue sous l'appellation GP-SR1-PC314 (314 Ah / 16 kWh). La fourchette 280–314 Ah / 14,3–16,1 kWh de la base technique reste cohérente, mais l'appellation « PC300 » n'est plus utilisée par le fabricant.

## 2. Règles métier pour le moteur de dimensionnement

Ces règles sont reprises de la base technique fournie ; elles sont aussi exposées en JSON dans `rules` pour un futur moteur de dimensionnement.

### 2.1 Séparation stricte des topologies 15S / 16S

| Topologie | Tension nominale | Charge / absorption | Coupure basse |
|---|---|---|---|
| **15S** | 48,0 V | 52,5–53,2 V | 45,0–46,0 V |
| **16S** | 51,2 V | 55,2–56,8 V | 48,0–48,0 V |

**Contrainte logicielle :** interdire strictement l'association en parallèle d'un module 15S et d'un module 16S sur le même bus DC.

### 2.2 Dimensionnement du courant DC (C-rate)

Courant maximal requis par l'onduleur :

```
I_onduleur_max = P_onduleur_VA / (η_onduleur × U_batterie_min)   →   112 A pour 5 kVA à 48 V
```

Condition de validation :

```
N_modules × I_décharge_continu_module ≥ I_onduleur_max
```

La colonne « Modules min 5 kVA » du tableau §1.2 applique exactement cette règle avec 112 A. Exemples : Pylontech US2000C (25 A) → 5 modules ; Pylontech US5000 (80 A) → 2 modules ; Gobel PC300 (200 A) → 1 module.

### 2.3 Dimensionnement mécanique de la baie 19"

```
P_baie_min = P_module + 100 mm
    100 mm = dégagement façade (connecteurs Amphenol / borniers M8, rayon de courbure
    des câbles 25–35 mm²)

H_baie_U = ceil(N_modules × (H_module_U + 0,5 U_ventilation)) + 4 U_distribution_DC
    4 U = jeu de barres type Victron Lynx Distributor + sectionneur DC
```

- Une baie standard de **600 mm** accepte les modules jusqu'à **500 mm** de profondeur ; au-delà, imposer une baie de **800 mm** minimum.
- **Charge mécanique :** glissières ou cornières de support latérales dès que le poids unitaire dépasse **25 kg** — ne jamais fixer uniquement par les oreilles avant.

### 2.4 Câblage parallèle, busbar et communication BMS-CAN

- **Limite par paire de câbles Amphenol** (Pylontech / Dyness / Pytes) : **100 A ou 120 A continus** par paire de câbles 25 ou 35 mm².
- **Règle de division sur busbar :** dès que le courant total du parc dépasse **100 A** ou à partir de **3–4 modules en parallèle**, ramener au minimum **2 paires de câbles de longueur strictement identique** (une depuis le haut de la chaîne, une depuis le bas) vers un jeu de barres commun protégé par des fusibles **MEGA-fuse 80 V DC** individuels.
- **Communication BMS-CAN avec Victron** (Cerbo GX / MultiPlus-II GX) : câble **VE.Can to CAN-bus BMS Type A** pour Pylontech, Pytes et BYD, puis activer **DVCC** dans Venus OS.

## 3. Achat professionnel & prix entreprise

### 3.1 Principe et méthode

- **Rexel est prioritaire** (« on privilégie Rexel comme toujours »). Les prix professionnels Rexel sont réservés aux comptes pro : le site public expose la référence, le statut et la disponibilité, mais **pas le prix**.
- Les autres distributeurs sont relevés à titre de comparaison ; un prix `TTC` est un prix public, pas un prix entreprise. Aucun prix n'est extrapolé ni converti de TTC en HT : seuls les prix HT explicitement affichés sont marqués `HT`.
- Un prix manquant donne `sur_devis` (jamais une estimation). Les prix sont hors transport ADR, hors options et hors pose ; revalider avant commande.
- Relevé du 2026-12-08. Méthode : pages produits publiques + API catalogue Rexel, pas de scraping authentifié.

### 3.2 Rexel — couverture réelle

- **Statut :** Aucune des 20 références en marque propre Rexel. Le seul Dyness (DL5.0C, SKU 75070527) est OBSOLETE (déstockage).
- **Prix :** Rexel n'expose aucun prix public (API sans champ tarifaire, fiche avec « Connectez-vous pour voir vos prix »). Tout chiffrage entreprise passe par le compte pro ou l'agence.
- **Périmètre vérifié :** `M2_140504 — 63 références de stockage, relevé du 08/12/2026`. Accès : <https://www.rexel.fr/frx/search?text=> puis fiche `/frx/p/<sku>` ; le chiffrage entreprise se fait dans l'espace client pro ou auprès de l'agence.

**Équivalents 48/51,2 V disponibles chez Rexel** (hors base technique, à qualifier techniquement) :

| Produit Rexel | SKU | Statut | Prix pro | Lien | Note |
|---|---|---|---|---|---|
| Batterie LFP MadEnR 51,2 V 100 Ah NG (5,12 kWh) | 74574961 | ACTIVE | Sur devis | [fiche](https://www.rexel.fr/frx/p/74574961) | Équivalent rack 48/51,2 V le plus proche distribué en marque propre Rexel (MadEnR). Prix pro masqué sans compte. |
| APstorage Batterie 51,2 V 5,12 kWh (APS Altenergy) | 75070529 | ACTIVE | Sur devis | [fiche](https://www.rexel.fr/frx/p/75070529) | Batterie basse tension 5,12 kWh compatible convertisseurs APsystems ; en stock selon la fiche Rexel. |
| APstorage Batterie 51,2 V 10 kWh (APS Altenergy) | 75552501 | ACTIVE | Sur devis | [fiche](https://www.rexel.fr/frx/p/75552501) | Version 10 kWh du même bloc basse tension APsystems ; prix pro masqué sans compte. |

**Références Rexel existantes (déstockage / sur devis) :**

| Modèle | SKU Rexel | Réf. fournisseur | Statut | Prix pro | Lien |
|---|---|---|---|---|---|
| DL5.0C / DL5.0C Pro | 75070527 | AWYDYNESS5KW $0426 $P | obsolete | Sur devis | [Rexel](https://www.rexel.fr/frx/p/75070527) |

**Références non couvertes par Rexel (19/20) :** US2000C, US3000C, US5000, UP5000, E-Box 48100R, V5 / V5° (chauffante), B4850, B3, SIMPO 5000, SE-G5.1 Pro-B, RW-M5.3-Pro, Battery-Box LVL 15.4, Battery-Box Premium LVS, eTower 5kWh, Hyperion / ESS X, LPBA48100-RM, BR-RM-48V100AH, GP-SR1-PC200, GP-SR1-PC300. Le détail et les alternatives sont au §3.4.

### 3.3 Autres distributeurs professionnels (comparatif)

| Modèle | Fournisseur | Prix | Type | Dispo. | Compte pro | Lien |
|---|---|---|---|---|---|---|
| US2000C | Energia di Sole | 699 € TTC | TTC | en stock | non | [fiche](https://energia-di-sole.fr/produit/batterie-lithium-pylontech-us2000c-48-v-24-kwh/) |
| US3000C | Allo Solar | 789 € TTC | TTC | en stock | non | [fiche](https://allo.solar/batterie-lithium-3-5kwh-us3000-pylontech.html) |
| US3000C | Frexolaire | 789 € TTC | TTC | sur commande | non | [fiche](https://www.frexolaire.com/produits/batterie-pylontech-us3000c/) |
| US5000 | Wattuneed | 799 € HT | HT | en stock | non | [fiche](https://www.wattuneed.com/fr/batteries-lithium/25955-batterie-lithium-lifepo4-48-kwh-pylontech-us5000-48-v-100-ah-communication-can-rs485-0768563815683.html) |
| US5000 | Allo Solar | 950 € TTC | TTC | en stock | non | [fiche](https://allo.solar/batterie-lithium-4-8kwh-us5000-pylontech.html) |
| US5000 | Frexolaire | 925 € TTC | TTC | en stock | non | [fiche](https://www.frexolaire.com/produits/batterie-pylontech-us5000/) |
| E-Box 48100R | Avel Heol | 749 € HT | HT | en stock | non | [fiche](https://avelheol.fr/batteries-solaires/1948-batterie-lithium-pytes-e-box-48100r-512-kwh-48v-avel-heol.html) |
| V5 / V5° (chauffante) | Allo Solar | 1 050 € TTC | TTC | en stock | non | [fiche](https://allo.solar/batterie-lithium-5kw-v5-pytes.html) |
| B4850 | Frexolaire | 490 € TTC | TTC | en stock | non | [fiche](https://www.frexolaire.com/produits/batterie-dyness-b4850-module-rack-48-v/) |
| DL5.0C / DL5.0C Pro | Frexolaire | 783 € TTC | TTC | en stock | non | [fiche](https://www.frexolaire.com/produits/batterie-dyness-dl5-0c-basse-tension/) |
| DL5.0C / DL5.0C Pro | Frexolaire | 870 € TTC | TTC | en stock | non | [fiche](https://www.frexolaire.com/produits/batterie-dyness-dl5-0c-pro-basse-tension/) |
| SIMPO 5000 | FV Componentes (ES) | 1 119 € TTC | TTC | en stock | non | [fiche](https://fvcomponentes.com/fr/produit/batterie-zyc-simpo-5000/) |
| SE-G5.1 Pro-B | Frexolaire | 808 € TTC | TTC | en stock | non | [fiche](https://www.frexolaire.com/produits/batterie-deye-se-g5-1-pro-b-5-12-kwh/) |
| SE-G5.1 Pro-B | Anysolars | Sur devis | sur_devis | inconnu | non | [fiche](https://anysolars.com/products/batterie-deye-lithium-5-12kwh-se-g5-1pro-b) |
| Battery-Box LVL 15.4 | Frexolaire | 6 204 € TTC | TTC | en stock | non | [fiche](https://www.frexolaire.com/produits/batterie-byd-battery-box-premium-lvl-15-4/) |
| Battery-Box Premium LVS | Avel Heol | 1 010 € HT | HT | en stock | non | [fiche](https://avelheol.fr/batteries-solaires-lithium/1174-byd-module-batterie-solaire-lithium-b-box-premium-lvs-4-0.html) |
| Battery-Box Premium LVS | Frexolaire | 3 726 € TTC | TTC | en stock | non | [fiche](https://www.frexolaire.com/produits/batterie-byd-battery-box-premium-lvs/) |
| LPBA48100-RM | Solarbex | 747 € TTC | TTC | en stock | non | [fiche](https://solarbex.com/fr/produit/batterie-lithium-felicity-lpba48100-ol-512-kwh-512-v-ip65/) |
| GP-SR1-PC200 | Gobel Power (direct) | Sur devis | sur_devis | inconnu | non | [fiche](https://www.gobelpower.com/gobel-power-gpsr1pc200-standard-51-2v-280ah-15kwh-lifepo4-server-rack-battery_p107.html) |
| GP-SR1-PC300 | Gobel Power (direct) | Sur devis | sur_devis | inconnu | non | [fiche](https://www.gobelpower.com/gobel-power-gpsr1pc314-standard-51-2v-314ah-16kwh-lifepo4-server-rack-battery_p297.html) |

### 3.4 Détail des offres par référence

**US2000C** — statut sourcing : `documente`

- Energia di Sole — 699 € TTC · en stock · sans compte · [fiche](https://energia-di-sole.fr/produit/batterie-lithium-pylontech-us2000c-48-v-24-kwh/)
  - _Prix affiché 699,00 € TTC (meta product:price:amount=699.00, mention « € TTC » sur la fiche). Prix barré 749,00 € visible. Aucun tarif HT affiché ; compte pro non testé._
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Seule référence 2,4 kWh 15S sourcée à prix public. Aucune offre Rexel : Pylontech n'est pas référencé chez Rexel FR.

**US3000C** — statut sourcing : `documente`

- Allo Solar — 789 € TTC · en stock · sans compte · [fiche](https://allo.solar/batterie-lithium-3-5kwh-us3000-pylontech.html)
  - _Prix public affiché 788,99 € TTC (JSON-LD price=788.99). Le code source contient aussi un champ price_info à 657,49 € (= 788,99 / 1,20), vraisemblable prix HT de base non libellé sur la page ; à confirmer avec le compte pro Allo Solar._
- Frexolaire — 789 € TTC · sur commande · sans compte · [fiche](https://www.frexolaire.com/produits/batterie-pylontech-us3000c/)
  - _Prix affiché « 788,57 € TTC ». Le JSON-LD porte availability=OutOfStock alors que la page affiche un stock : vérifier la disponibilité réelle avant commande._
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Deux offres FR cohérentes autour de 788 € TTC. Attention au stock Frexolaire.

**US5000** — statut sourcing : `documente`

- Wattuneed — 799 € HT · en stock · sans compte · [fiche](https://www.wattuneed.com/fr/batteries-lithium/25955-batterie-lithium-lifepo4-48-kwh-pylontech-us5000-48-v-100-ah-communication-can-rs485-0768563815683.html)
  - _Prix HT explicitement présent dans les données produit (price_tax_exc=799,00 ; price_tax_inc=966,79 = TVA 21 % belge). Boutique belge livrant en France (frais de port estimés 35,82 à 121,55 €). Écotaxe Bebat 114,73 € HTVA en sus pour la Belgique. Compte pro non requis pour voir le prix._
- Allo Solar — 950 € TTC · en stock · sans compte · [fiche](https://allo.solar/batterie-lithium-4-8kwh-us5000-pylontech.html)
  - _Prix public 949,99 € TTC (JSON-LD). Champ price_info du HTML à 791,66 € (= /1,20) : prix HT de base probable, non affiché._
- Frexolaire — 925 € TTC · en stock · sans compte · [fiche](https://www.frexolaire.com/produits/batterie-pylontech-us5000/)
  - _Prix affiché « 924,53 € TTC » (plage 851,88 à 924,53 € TTC selon variante). Disponible._
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Meilleur prix HT vérifié du panel : Wattuneed 799,00 € HT. Les offres FR affichent ~925-950 € TTC.

**UP5000** — statut sourcing : `a_documenter`

- Aucune offre chiffrée à ce jour.
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Aucune offre trouvée pour la UP5000 (variante 100 Ah / 50 A continu de la US5000). Les distributeurs FR listent la US5000 à la place : c'est vraisemblablement le modèle à retenir au catalogue. Vérifications : Requête « UP5000 » : 0 résultat chez Rexel. La seule occurrence d'« UP5000 » dans le moteur Rexel est un onduleur Epever (SKU non retenu car hors sujet).

**E-Box 48100R** — statut sourcing : `documente`

- Avel Heol — 749 € HT · en stock · sans compte · [fiche](https://avelheol.fr/batteries-solaires/1948-batterie-lithium-pytes-e-box-48100r-512-kwh-48v-avel-heol.html)
  - _HT et TTC affichés dans les données produit : price_tax_exc=748,75 € / price_tax_inc=898,50 € (TVA FR 20 %). Référence exacte « E-BOX-48100R-C 5,12 kWh 48V ». Prix pro HT directement visible, pas de compte requis._
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Une des meilleures offres du panel : 748,75 € HT affiché publiquement chez un distributeur FR. Attention profondeur 620 mm → baie 800 mm requise.

**V5 / V5° (chauffante)** — statut sourcing : `documente`

- Allo Solar — 1 050 € TTC · en stock · sans compte · [fiche](https://allo.solar/batterie-lithium-5kw-v5-pytes.html)
  - _Prix public 1 049,99 € TTC. Version « V5° chauffage intégré » (résistance interne), ce qui explique le surcoût vs E-Box. Le code source contient un prix de base HT non libellé (≈875 € = /1,20)._
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Version chauffante disponible en stock FR. Prévoir l'armoire dédiée si pose en extérieur/local non chauffé.

**B4850** — statut sourcing : `documente`

- Frexolaire — 490 € TTC · en stock · sans compte · [fiche](https://www.frexolaire.com/produits/batterie-dyness-b4850-module-rack-48-v/)
  - _Prix affiché 489,98 € TTC (JSON-LD price=489.98, availability InStock). Module rack 48 V 2,4 kWh. HT non affiché (≈408 € calculé)._
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Seule offre trouvée. Rexel ne référence plus Dyness en direct (voir DL5.0C, SKU obsolète).

**B3** — statut sourcing : `a_documenter`

- Aucune offre chiffrée à ce jour.
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Aucune offre. La B3 (75 Ah / 3,6 kWh, 15S) semble avoir été remplacée par la DL5.0C chez les distributeurs FR ; Frexolaire ne liste que B4850, DL5.0C et DL5.0C Pro. Vérifications : « Dyness », « B3 » : aucun produit batterie chez Rexel FR.

**DL5.0C / DL5.0C Pro** — statut sourcing : `documente`

- Rexel — Sur devis · obsolete · compte pro requis · [fiche](https://www.rexel.fr/frx/p/75070527)
  - _Référence catalogue Rexel (statut OBSOLETE, marque APS Altenergy). Vérifier la disponibilité réelle et le prix pro avant commande._
- Frexolaire — 783 € TTC · en stock · sans compte · [fiche](https://www.frexolaire.com/produits/batterie-dyness-dl5-0c-basse-tension/)
  - _Version standard : 783,02 € TTC affichés (JSON-LD, InStock)._
- Frexolaire — 870 € TTC · en stock · sans compte · [fiche](https://www.frexolaire.com/produits/batterie-dyness-dl5-0c-pro-basse-tension/)
  - _Version DL5.0C Pro : 870,24 € TTC affichés. Écart de ~87 € TTC entre standard et Pro._
- **Rexel :** Référence Rexel 75070527 (OBSOLETE, marque APS Altenergy / Dyness) : stock résiduel en déstockage, prix pro sur devis (compte Rexel requis).
- **Synthèse :** Cas typique du rebrand : Dyness est distribué chez Rexel via APS Altenergy, mais la référence est passée OBSOLETE (relevé 08/12/2026). Le stock résiduel peut encore être vendu en déstockage — à négocier, mais pas de réapprovisionnement.

**SIMPO 5000** — statut sourcing : `documente`

- FV Componentes (ES) — 1 119 € TTC · en stock · sans compte · [fiche](https://fvcomponentes.com/fr/produit/batterie-zyc-simpo-5000/)
  - _Prix JSON-LD 1 118,64 € (availability InStock), page FR d'un revendeur espagnol. Devise EUR confirmée, mais la TVA appliquée (espagnole 21 % ?) et les frais de livraison FR ne sont pas affichés sur la fiche : traiter comme indicatif._
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Aucun distributeur FR identifié pour ZYC. Seule offre UE : revendeur espagnol, prix HT/TTC non désambiguïsé → confiance basse. Pour un achat récurrent, passer par un importateur FR ou demander un devis direct ZYC.

**SE-G5.1 Pro-B** — statut sourcing : `documente`

- Frexolaire — 808 € TTC · en stock · sans compte · [fiche](https://www.frexolaire.com/produits/batterie-deye-se-g5-1-pro-b-5-12-kwh/)
  - _Prix affiché 808,50 € TTC (JSON-LD, InStock). Prix public ; HT non affiché (≈674 € calculé)._
- Anysolars — Sur devis · inconnu · sans compte · [fiche](https://anysolars.com/products/batterie-deye-lithium-5-12kwh-se-g5-1pro-b)
  - _Fiche produit existante mais le site a renvoyé HTTP 429 (rate limit) à chaque tentative de relevé : prix non lu, donc non reporté. À revérifier manuellement._
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Prix FR correct (~808 € TTC) chez Frexolaire. Avel Heol et Wattuneed ne listent que la gamme Deye SE-F (16 kWh) et SE-F16 Max, pas la SE-G5.1.

**RW-M5.3-Pro** — statut sourcing : `a_documenter`

- Aucune offre chiffrée à ce jour.
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Non trouvée. Les distributeurs FR listent la SE-G5.1 Pro-B (5,12 kWh) mais pas la RW-M5.3-Pro (5,32 kWh). Modèle probablement hors gamme FR / à importer. Vérifications : Aucun produit Deye chez Rexel FR (0 résultat sur « Deye », « Deye batterie », « RW-M5.3 »).

**Battery-Box LVL 15.4** — statut sourcing : `documente`

- Frexolaire — 6 204 € TTC · en stock · sans compte · [fiche](https://www.frexolaire.com/produits/batterie-byd-battery-box-premium-lvl-15-4/)
  - _Prix affiché 6 203,84 € TTC (JSON-LD, InStock) pour l'armoire 15,36 kWh. Soit ≈404 €/kWh TTC — cohérent avec un produit BYD haut de gamme. HT non affiché._
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Armoire complète (BMU + modules) à ~6 204 € TTC. Rexel ne référence pas BYD (la seule occurrence « BYD » du moteur est une batterie plomb R.Stahl sans rapport).

**Battery-Box Premium LVS** — statut sourcing : `documente`

- Avel Heol — 1 010 € HT · en stock · sans compte · [fiche](https://avelheol.fr/batteries-solaires-lithium/1174-byd-module-batterie-solaire-lithium-b-box-premium-lvs-4-0.html)
  - _Module d'extension LVS 4.0 (4 kWh) seul : price_tax_exc=1 010,00 € / price_tax_inc=1 212,00 €. ATTENTION : c'est un module additionnel, pas un système complet (il manque BMU + socle)._
- Frexolaire — 3 726 € TTC · en stock · sans compte · [fiche](https://www.frexolaire.com/produits/batterie-byd-battery-box-premium-lvs/)
  - _Page « système LVS 4 à 24 kWh » avec 4 paliers de prix JSON-LD : 3 725,99 / 4 835,38 / 5 944,78 / 7 054,16 € TTC. Le palier 3 725,99 € correspond vraisemblablement à la config 1 module (3,84 kWh) avec BMU + socle, mais l'association exacte palier↔config n'est pas explicite sur la page : à faire confirmer par devis._
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Statut partiel car la config « 1 module » n'est pas identifiée sans ambiguïté chez Frexolaire, et le prix Avel Heol ne couvre que le module nu. Prévoir BMU + socle en plus (~à chiffrer).

**eTower 5kWh** — statut sourcing : `a_documenter`

- Aucune offre chiffrée à ce jour.
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Aucune offre FR/UE identifiée. Marque distribuée surtout au Benelux/Scandinavie et en Afrique du Sud ; pas de revendeur FR trouvé. Vérifications : « Freedom Won » : 0 résultat chez Rexel FR.

**Hyperion / ESS X** — statut sourcing : `a_documenter`

- Aucune offre chiffrée à ce jour.
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Aucune offre. BMZ Group (allemand) a recentré son activité sur les systèmes C&I et l'après-vente ; la gamme rack Hyperion/ESS X n'apparaît plus chez les distributeurs FR interrogés. Vérifications : « BMZ » : 0 résultat chez Rexel FR.

**LPBA48100-RM** — statut sourcing : `documente`

- Solarbex — 747 € TTC · en stock · sans compte · [fiche](https://solarbex.com/fr/produit/batterie-lithium-felicity-lpba48100-ol-512-kwh-512-v-ip65/)
  - _Variante LPBA48100-**OL** (IP65) et non -RM : 747,00 € affichés (meta product:price:amount=747.00, page FR d'un revendeur espagnol, TVA/livraison FR à confirmer). La -RM (rack 19 pouces) n'est pas la référence listée._
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Statut partiel : la référence exacte -RM n'a pas été trouvée ; seule la -OL (IP65, non rack) est listée. Ne pas substituer sans validation technique (encombrement et fixation différents).

**BR-RM-48V100AH** — statut sourcing : `a_documenter`

- Aucune offre chiffrée à ce jour.
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Aucune offre. Basengreen vend essentiellement en direct (site propre, AliExpress) sans réseau de distribution FR identifié. Vendeur hors circuit pro FR → vigilance garantie/SAV. Vérifications : « Basengreen » : 0 résultat chez Rexel FR.

**GP-SR1-PC200** — statut sourcing : `partiel`

- Gobel Power (direct) — Sur devis · inconnu · sans compte · [fiche](https://www.gobelpower.com/gobel-power-gpsr1pc200-standard-51-2v-280ah-15kwh-lifepo4-server-rack-battery_p107.html)
  - _Prix affiché sur le site : 1 996 (JSON-LD). Devise NON confirmée : le store affiche majoritairement des « $ » (USD par défaut) et quelques « € »/« EUR » (sélecteur de devise). Je ne reporte donc aucun prix EUR. DISCREPANCE PRODUIT : le GP-SR1-PC200 vendu est 51,2 V / 280 Ah / 15 kWh — « PC200 » désigne le BMS 200 A, pas 200 Ah/10,24 kWh._
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Vente directe uniquement (aucun revendeur FR). Prix à demander en EUR avec transport et droits. Capacité réelle 15 kWh ≠ 10,24 kWh annoncés dans la base technique → corriger la fiche produit.

**GP-SR1-PC300** — statut sourcing : `partiel`

- Gobel Power (direct) — Sur devis · inconnu · sans compte · [fiche](https://www.gobelpower.com/gobel-power-gpsr1pc314-standard-51-2v-314ah-16kwh-lifepo4-server-rack-battery_p297.html)
  - _Référence « PC314 » (314 Ah / 16 kWh) = équivalent PC300 de la base technique. Prix affiché 2 280 (JSON-LD), devise non confirmée (USD/EUR). Aucun prix EUR fiable → sur devis._
- **Rexel :** Non référencé chez Rexel FR au 08/12/2026 (catégorie stockage PV M2_140504) : voir les équivalents MadEnR / APstorage en §3.2 de la documentation.
- **Synthèse :** Vente directe. Le modèle catalogue actuel s'appelle GP-SR1-PC314 (314 Ah / 16 kWh), cohérent avec la fourchette 280-314 Ah de la base technique. Prix EUR à confirmer.

### 3.5 Références sans offre documentée

- **UP5000** — Aucune offre trouvée pour la UP5000 (variante 100 Ah / 50 A continu de la US5000). Les distributeurs FR listent la US5000 à la place : c'est vraisemblablement le modèle à retenir au catalogue. Vérifications : Requête « UP5000 » : 0 résultat chez Rexel. La seule occurrence d'« UP5000 » dans le moteur Rexel est un onduleur Epever (SKU non retenu car hors sujet).
- **B3** — Aucune offre. La B3 (75 Ah / 3,6 kWh, 15S) semble avoir été remplacée par la DL5.0C chez les distributeurs FR ; Frexolaire ne liste que B4850, DL5.0C et DL5.0C Pro. Vérifications : « Dyness », « B3 » : aucun produit batterie chez Rexel FR.
- **RW-M5.3-Pro** — Non trouvée. Les distributeurs FR listent la SE-G5.1 Pro-B (5,12 kWh) mais pas la RW-M5.3-Pro (5,32 kWh). Modèle probablement hors gamme FR / à importer. Vérifications : Aucun produit Deye chez Rexel FR (0 résultat sur « Deye », « Deye batterie », « RW-M5.3 »).
- **eTower 5kWh** — Aucune offre FR/UE identifiée. Marque distribuée surtout au Benelux/Scandinavie et en Afrique du Sud ; pas de revendeur FR trouvé. Vérifications : « Freedom Won » : 0 résultat chez Rexel FR.
- **Hyperion / ESS X** — Aucune offre. BMZ Group (allemand) a recentré son activité sur les systèmes C&I et l'après-vente ; la gamme rack Hyperion/ESS X n'apparaît plus chez les distributeurs FR interrogés. Vérifications : « BMZ » : 0 résultat chez Rexel FR.
- **BR-RM-48V100AH** — Aucune offre. Basengreen vend essentiellement en direct (site propre, AliExpress) sans réseau de distribution FR identifié. Vendeur hors circuit pro FR → vigilance garantie/SAV. Vérifications : « Basengreen » : 0 résultat chez Rexel FR.

### 3.6 Accessoires (baies, busbar, fusibles)

| Besoin | Fournisseur | Produit | Prix | Lien | Note |
|---|---|---|---|---|---|
| Baie / armoire 19" pour batteries Pylontech US3000 / US5000 | Rexel | SunRak maxi 20 batteries US3000/Atrix ou 16 batteries US5000 | Sur devis | [fiche](https://www.rexel.fr/frx/p/74374018) | Armoire vendue vide ; prix pro masqué sans compte Rexel. |
| Armoire dédiée batteries | Allo Solar | Armoire 3 batteries Pytes V5 / V5a | 543 € TTC | [fiche](https://allo.solar/armoire-pour-3-batteries-v5-v5a-pytes.html) | Accessoire : armoire dédiée 3 batteries V5/V5a, 542,99 € TTC. Utile pour un pack 15 kWh en armoire fermée. |
| Baie 19 pouces pour batteries (21U, 600 mm) | Avel Heol | Baie 19 pouces pour batteries (21U, 600 mm) | 470 € HT | [fiche](https://avelheol.fr/catalogue-solaire-au-detail/1619-baie-19-pouces-batteries-socamont-21u.html) | Baie Socamont 21U dédiée batteries : 470,00 € HT / 564,00 € TTC (relevé 08/12/2026). Version 27U également dispo. Suffisant pour 4-5 modules + 4U de distribution DC. Vérifier la profondeur (600 mm) : insuffisante pour Pytes E-Box 620 mm et Gobel PC300 680 mm. |
| Baie 19 pouces 800 mm (modules profonds) | Avel Heol | Baie 19 pouces 800 mm (modules profonds) | Sur devis | [fiche](https://avelheol.fr/catalogue-solaire-au-detail/1622-baie-19-pouces-pour-batteries-socamont-27u.html) | Baie Socamont 27U (réf. 1622) : page existante mais prix non relevé. À chiffrer pour les modules >500 mm de profondeur (Pytes, Gobel). |
| Armoire batteries Pytes R-Box Indoor | Avel Heol | Armoire batteries Pytes R-Box Indoor | 182 € HT | [fiche](https://avelheol.fr/catalogue-solaire-au-detail/1951-armoire-de-batterie-exterieure-pytes-r-box-oc.html) | Armoire Pytes R-Box Indoor pour E-BOX 48100 : 182,50 € HT / 219,00 € TTC. Solution coffret fermé pour 1 module. |
| Jeu de barres DC / Lynx Distributor M10 | Rexel | Jeu de barres DC / Lynx Distributor M10 | Sur devis | [fiche](https://www.rexel.fr/frx/p/74240881) | SKU 74240881, Victron « Lynx Distributor (M10) », ACTIVE, rexelPartNumber MP6LYN060102010. 4 emplacements fusibles + LED d'état. Prix pro masqué. |
| Fusibles MEGA 80 V DC + porte-fusible | Rexel | Fusibles MEGA 80 V DC + porte-fusible | Sur devis | [fiche](https://www.rexel.fr/frx/p/72676723) | Porte-fusible MEGA SKU 72676723 (ACTIVE, en stock). Fusibles associés : 74919213 (200 A/80 V, 5 pcs), 74574953 (125 A/80 V, 5 pcs), 74574936 (100 A/80 V). Tous ACTIVE. Prix pro masqués. |

### 3.7 Sources non vérifiées

Recherche du 08/12/2026. Sites inaccessibles depuis l'environnement de recherche (DNS bloqué / 403 / anti-bot) : 123batterie.fr, Oscaro Power, NKON, Levac Solar, Blue Solar, Reestart Solar. Leur offre n'est pas absente du marché : elle n'a pas pu être vérifiée. Aucun prix n'est extrapolé ; un prix TTC public n'est pas un prix entreprise.

## 4. Intégration dans l'application

- `data/rack_batteries/catalog.json` est embarqué dans les ressources Qt (`src/CMakeLists.txt`) et fusionné avec le catalogue EVShop par `CatalogStore::loadBundledBatteries()`, avec `source = "rack"`.
- Le dialogue **Catalogue batteries** affiche la source, les prix entreprise HT, les caractéristiques rack (U, profondeur de baie, courants, protocole, compatibilité Victron) et les fournisseurs. Un filtre permet de n'afficher que le rack 48 V.
- Champs dérivés calculés à partir du JSON : `energy_usable_kwh`, `modules_min_5kva`, `bay_depth_min_mm`. Côté application, `CatalogStore` calcule en plus `price_eur` et `eur_per_kwh` à partir de la meilleure offre chiffrée.
- **Politique prix :** une offre `HT` chiffrée est préférée ; à défaut seulement, un prix `TTC` public est affiché et signalé comme tel. Sans prix, l'interface affiche « Prix pro sur devis ».

## 5. Limites

- Aucune batterie n'a été testée physiquement ; les capacités et DOD sont celles des fiches constructeur fournies.
- Les prix entreprise ne sont pas publics chez la plupart des distributeurs pro (Rexel inclus) : ils restent à confirmer sur devis.
- Les prix n'incluent ni transport ADR (200 à 1 000 € selon la masse), ni câblage, ni coffret, ni pose.
- La compatibilité Victron indiquée reprend les règles de la base technique ; elle ne remplace pas la validation du profil CAN et du paramétrage DVCC.
- Les capacités de la PC300 varient selon la configuration (280–314 Ah) : les valeurs retenues sont la borne basse, par prudence.
- **Écarts terrain signalés au §1.3** : le Gobel « PC200 » est vendu 280 Ah / 15 kWh (PC200 = BMS 200 A) et le PC300 est devenu PC314 ; la Felicity trouvée est la variante -OL (IP65), pas la -RM rack. Ces écarts sont documentés, pas corrigés en silence.
- **Rexel** : aucune des 20 références n'est disponible en marque propre Rexel au 08/12/2026 ; les équivalents MadEnR / APstorage du §3.2 restent à qualifier techniquement (protocole, compatibilité onduleur).
- **Sources non vérifiées** : plusieurs distributeurs pro (123batterie.fr, Oscaro Power, NKON, Levac Solar, Blue Solar, Reestart Solar) étaient inaccessibles depuis l'environnement de recherche. Leur absence du comparatif ne signifie pas absence de l'offre sur le marché.
- Les prix mélangent volontairement deux natures : prix **HT entreprise** quand ils sont affichés, prix **TTC public** sinon. Ils ne sont pas comparables directement et ne constituent pas un devis.
