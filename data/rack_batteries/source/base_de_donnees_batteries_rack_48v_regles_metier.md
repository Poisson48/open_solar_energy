# Base de Données Technique : Batteries Lithium Rack 19" & Empilables (48 V / 51,2 V)

Ce document recense les caractéristiques techniques normalisées des principales batteries lithium LiFePO4 (LFP) basse tension au format rack 19 pouces ou empilable disponibles sur le marché européen, ainsi que les règles d'ingénierie nécessaires à leur intégration dans un moteur de dimensionnement photovoltaïque.

---

## 1. Spécifications Techniques des Modules (Format Rack 19" & Empilable)

*Note dimensionnelle : 1U rack = 44,45 mm. La largeur standard d'un châssis rack 19" est de 440 à 442 mm hors oreilles de fixation (482,6 mm avec oreilles).*

| Marque | Modèle | Tension nominale | Topologie | Capacité (Ah) | Capacité brute (kWh) | DOD recommandé | Capacité utile (kWh) | Courant charge max continu (A) | Courant décharge max continu (A) | Courant crête (A) | Largeur (mm) | Profondeur (mm) | Hauteur (mm) | Hauteur Rack (U) | Poids (kg) | Protocole Bus | Compatibilité Victron | Max modules en parallèle (sans hub) |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **Pylontech** | **US2000C** | 48,0 V | 15S | 50 | 2,40 | 95 % | 2,28 | 25 | 25 | 50 (15s) | 442 | 410 | 89 | 2,0 U | 22,5 | CAN / RS485 | Officielle (Type A) | 16 |
| **Pylontech** | **US3000C** | 48,0 V | 15S | 74 | 3,55 | 95 % | 3,37 | 37 | 37 | 74 (15s) | 442 | 410 | 132 | 3,0 U | 32,0 | CAN / RS485 | Officielle (Type A) | 16 |
| **Pylontech** | **US5000** | 48,0 V | 15S | 100 | 4,80 | 95 % | 4,56 | 75 | 80 | 100 (15s) | 442 | 420 | 161 | 3,6 U | 38,0 | CAN / RS485 | Officielle (Type A) | 16 |
| **Pylontech** | **UP5000** | 48,0 V | 15S | 100 | 4,80 | 90 % | 4,32 | 50 | 50 | 100 (15s) | 442 | 420 | 161 | 3,6 U | 39,7 | CAN / RS485 | Officielle (Type A) | 16 |
| **Pytes** | **E-Box 48100R** | 51,2 V | 16S | 100 | 5,12 | 90 % | 4,61 | 100 | 100 | 150 (15s) | 440 | 620 | 117 | 2,6 U | 51,0 | CAN / RS485 | Officielle (Type A) | 16 |
| **Pytes** | **V5 / V5°** *(chauffante)* | 51,2 V | 16S | 100 | 5,12 | 90 % | 4,61 | 100 | 100 | 150 (15s) | 440 | 530 | 140 | 3,1 U | 44,0 | CAN / RS485 | Officielle (Type A) | 16 |
| **Dyness** | **B4850** | 48,0 V | 15S | 50 | 2,40 | 95 % | 2,28 | 25 | 25 | 50 (15s) | 480 | 360 | 90 | 2,0 U | 22,0 | CAN / RS485 | Officielle | 40 |
| **Dyness** | **B3** | 48,0 V | 15S | 75 | 3,60 | 95 % | 3,42 | 37,5 | 37,5 | 75 (15s) | 480 | 400 | 132 | 3,0 U | 30,0 | CAN / RS485 | Officielle | 40 |
| **Dyness** | **DL5.0C / DL5.0C Pro** | 51,2 V | 16S | 100 | 5,12 | 90 % | 4,61 | 75 | 100 | 110 (15s) | 558 | 545 | 150 | Empilable / Mural | 54,0 | CAN / RS485 | Officielle | 50 |
| **ZYC Energy** | **SIMPO 5000** | 51,2 V | 16S | 100 | 5,12 | 95 % | 4,86 | 100 | 100 | 120 (15s) | 440 | 480 | 134 | 3,0 U | 44,0 | CAN / RS485 | Officielle | 16 |
| **Deye** | **SE-G5.1 Pro-B** | 51,2 V | 16S | 100 | 5,12 | 90 % | 4,61 | 50 | 100 | 150 (2min) | 440 | 540 | 133 | 3,0 U | 44,0 | CAN / RS485 | Compatible CAN | 64 |
| **Deye** | **RW-M5.3-Pro** | 51,2 V | 16S | 104 | 5,32 | 90 % | 4,79 | 50 | 100 | 150 (2min) | 440 | 560 | 133 | 3,0 U | 45,0 | CAN / RS485 | Compatible CAN | 32 |
| **BYD** | **Battery-Box LVL 15.4** | 51,2 V | 16S | 300 | 15,36 | 95 % | 14,59 | 250 | 250 | 375 (5s) | 500 | 575 | 650 | Format armoire | 164,0 | CAN (via BMU) | Officielle | 64 |
| **BYD** | **Battery-Box Premium LVS** *(1 module)* | 51,2 V | 16S | 75 | 3,84 | 95 % | 3,65 | 65 | 65 | 90 (5s) | 650 | 298 | 233 | Empilable (1-6/tour) | 45,0 | CAN (via BMU) | Officielle | 64 |
| **Freedom Won** | **eTower 5kWh** | 52,0 V | 16S | 100 | 5,20 | 90 % | 4,68 | 75 | 100 | 150 (15s) | 442 | 485 | 175 | 4,0 U | 45,0 | CAN | Officielle | 16 |
| **BMZ** | **Hyperion / ESS X** *(rack)* | 51,2 V | 16S | 100 | 5,12 | 90 % | 4,61 | 50 | 100 | 120 (15s) | 442 | 420 | 133 | 3,0 U | 43,0 | CAN | Officielle | 16 |
| **Felicity Solar** | **LPBA48100-RM** | 51,2 V | 16S | 100 | 5,12 | 90 % | 4,61 | 60 | 80 | 100 (15s) | 442 | 460 | 155 | 3,5 U | 43,0 | CAN / RS485 | Compatible Pylontech | 12 |
| **Basengreen** | **BR-RM-48V100AH** | 51,2 V | 16S | 100 | 5,12 | 90 % | 4,61 | 100 | 100 | 120 (15s) | 442 | 480 | 133 | 3,0 U | 43,5 | CAN / RS485 | Compatible Victron/Deye | 16 |
| **Gobel Power** | **GP-SR1-PC200** | 51,2 V | 16S | 200 | 10,24 | 90 % | 9,22 | 150 | 150 | 200 (15s) | 442 | 580 | 222 | 5,0 U | 84,0 | CAN / RS485 | Compatible Victron/Deye | 16 |
| **Gobel Power** | **GP-SR1-PC300** | 51,2 V | 16S | 280-314 | 14,3-16,1 | 90 % | 12,9-14,5 | 200 | 200 | 250 (15s) | 442 | 680 | 266 | 6,0 U | 115,0 | CAN / RS485 | Compatible Victron/Deye | 16 |

---

## 2. Règles Métier pour Moteur de Dimensionnement & Configuration

Ces règles permettent d'automatiser la vérification de cohérence technique entre le parc batterie, l'onduleur hybride et l'enveloppe mécanique (baie 19").

### 2.1. Séparation stricte des topologies 15S vs 16S
* **Topologie 15S (48,0 V nominal) :** Concerne principalement *Pylontech* (`US2000C`, `US3000C`, `US5000`, `UP5000`) et les anciennes gammes *Dyness* (`B4850`, `B3`).
  * Tension de charge / absorption : `52,5 V` à `53,2 V`.
  * Tension de coupure basse : `45,0 V` à `46,0 V`.
* **Topologie 16S (51,2 V nominal) :** Concerne *Pytes*, *ZYC*, *Deye*, *BYD*, *Dyness DL5.0C*, *Felicity*, *Basengreen*, *Gobel Power*.
  * Tension de charge / absorption : `55,2 V` à `56,8 V`.
  * Tension de coupure basse : `48,0 V`.
* **Contrainte logicielle :** Interdire strictement l'association en parallèle d'un module 15S et d'un module 16S sur le même bus DC.

### 2.2. Dimensionnement du courant DC (C-rate) par rapport à l'onduleur
Le logiciel doit vérifier que la somme des courants continus admissibles par les modules couvre le courant maximal absorbé ou injecté par l'onduleur à pleine puissance :
* Formule de calcul du courant DC maximal requis par l'onduleur :
  $$I_{\text{onduleur\_max}} = \frac{P_{\text{onduleur\_VA}}}{\eta_{\text{onduleur}} \times U_{\text{batterie\_min}}}$$
  *(Exemple : pour un onduleur 5 000 VA avec $\eta = 0,93$ à $48\text{ V}$, $I_{\text{max}} \approx 112\text{ A}$).*
* Condition de validation :
  $$N_{\text{modules}} \times I_{\text{décharge\_continu\_module}} \ge I_{\text{onduleur\_max}}$$
  *Exemple concret :* Avec des `Pylontech US2000C` (25 A continu), il faut au minimum **5 modules** pour soutenir un onduleur 5 kVA à pleine charge continue, contre **2 modules** avec des `Pylontech US5000` (80 A continu) ou `Pytes E-Box 48100R` (100 A continu).

### 2.3. Dimensionnement mécanique de la baie 19 pouces
* **Profondeur minimale de la baie :**
  $$P_{\text{baie\_min}} = P_{\text{module}} + 100\text{ mm}$$
  *(Les 100 mm correspondent au dégagement nécessaire en façade pour les connecteurs Amphenol / borniers M8 et le rayon de courbure des câbles 25–35 mm²).*
  * *Alerte automatique :* Une baie standard de `600 mm` accepte les modules jusqu'à `500 mm` de profondeur (ex. Pylontech US5000 = 420 mm). Au-delà (ex. `Pytes E-Box 48100R` = 620 mm ou `Gobel Power PC300` = 680 mm), imposer une baie de `800 mm` minimum.
* **Hauteur minimale en Unités (U) :**
  $$H_{\text{baie\_U}} = \lceil N_{\text{modules}} \times (H_{\text{module\_U}} + 0,5\text{ U}_{\text{ventilation}}) \rceil + 4\text{ U}_{\text{distribution\_DC}}$$
  *(Prévoir 4 U pour intégrer le jeu de barres type Victron Lynx Distributor et le sectionneur DC).*
* **Charge mécanique :** Imposer des glissières / cornières de support latérales dès que le poids unitaire dépasse `25 kg` (ne jamais fixer uniquement par les oreilles avant).

### 2.4. Règles de câblage parallèle & Busbar
* **Limite par paire de câbles Amphenol (Pylontech / Dyness / Pytes) :** Les connecteurs rapides standard sont limités à `100 A` ou `120 A` continus par paire de câbles (`25 mm²` ou `35 mm²`).
* **Règle de division sur Busbar :** Dès que le courant total du parc dépasse `100 A` (ou à partir de 3–4 modules en parallèle), ramener au minimum **2 paires de câbles de longueur strictement identique** (une paire depuis le haut de la chaîne, une paire depuis le bas) vers un jeu de barres commun protégé par fusibles MEGA-fuse 80 V DC individuels.
* **Communication BMS-Can :** Avec Victron Energy (Cerbo GX / MultiPlus-II GX), sélectionner systématiquement le câble **VE.Can to CAN-bus BMS Type A** pour *Pylontech*, *Pytes* et *BYD*, et activer le paramètre **DVCC** dans Venus OS.