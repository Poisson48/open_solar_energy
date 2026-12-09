# Catalogue batteries rack 19" & empilables 48 V / 51,2 V

Base de données technique et sourcing professionnel des batteries LiFePO4 basse tension
au format rack 19 pouces ou empilable, embarquée dans l'application.

## Fichiers

| Fichier | Rôle |
|---|---|
| `catalog.json` | **Source de vérité** : 20 références, caractéristiques, règles métier et offres d'achat. |
| `catalog.csv` | Export tableur (`;`, UTF-8 BOM) généré depuis le JSON. |
| `source/` | Archive verbatim de la base technique fournie le 8 décembre 2026 (sha256 vérifié par le script). |
| `../../docs/CATALOGUE-BATTERIES-RACK-48V.md` | Catalogue lisible : tableaux, règles de dimensionnement, sourcing. |

## Schéma (`ose.rack.batteries/1`)

Champs principaux d'une référence :

- `id`, `brand`, `model`, `name`, `family`, `form`, `chemistry` (`LFP`)
- `topology` (`15S` / `16S`), `voltage_nominal_v`, `voltage_min_v`, `voltage_max_v`,
  `absorption_voltage_v`, `cutoff_voltage_v`
- `capacity_ah`, `energy_kwh`, `dod_pct`, `energy_usable_kwh`
  (`capacity_ah_range` / `energy_kwh_range` / `energy_usable_kwh_range` si la capacité varie)
- `charge_current_max_a`, `discharge_current_max_a`, `peak_current_a`, `peak_duration_s`
- `width_mm`, `depth_mm`, `height_mm`, `rack_u`, `mass_kg`
- `bus_protocols`, `victron_compat`, `victron_cable`, `max_parallel`
- `bay_depth_min_mm` (= profondeur + 100 mm), `modules_min_5kva` (= ⌈112 A / I décharge⌉)
- `charger`, `inverter`, `bms_recommendation`, `protection`, `verdict`, `notes`
- `sourcing.offres[]` : `fournisseur`, `url`, `sku`, `prix_eur`, `type_prix`
  (`HT` / `TTC` / `sur_devis`), `compte_pro_requis`, `disponibilite`, `date_releve`,
  `note`, `confiance`

Le bloc racine `rules` expose les constantes de dimensionnement (112 A pour 5 kVA,
marge de baie de 100 mm, seuils busbar) pour un futur moteur de calcul. Le bloc
`accessories` recense les baies 19" compatibles.

## Sourcing (`sourcing`)

Chaque référence porte un bloc `sourcing` :

- `status` : `documente` (au moins une offre chiffrée), `partiel` (offres sans prix),
  `a_documenter` (rien de vérifié) ;
- `offres[]` : offres réellement consultées (`fournisseur`, `url`, `sku`, `prix_eur`,
  `type_prix`, `compte_pro_requis`, `disponibilite`, `date_releve`, `note`, `confiance`) ;
- `note_rexel` : statut Rexel de la référence (Rexel est prioritaire mais ne distribue
  presque aucune de ces marques en propre) ;
- `note` : synthèse d'arbitrage (distributeur le plus pertinent, piège éventuel).

Le bloc racine `rexel` centralise la couverture Rexel du 08/12/2026 (aucune référence en
marque propre, DL5.0C en déstockage) et les **équivalents MadEnR / APstorage** disponibles
chez Rexel. `sourcing_caveat` liste les distributeurs qui n'ont pas pu être vérifiés.

Le bloc `accessories` couvre les baies 19" (Socamont, SunRak), le busbar (Lynx Distributor)
et les fusibles MEGA 80 V DC.

## Prix entreprise (HT)

- **Rexel est prioritaire.** Les prix professionnels Rexel sont réservés aux comptes pro :
  le site public expose la référence, le statut et la disponibilité, mais **pas le prix**.
  Ces lignes restent « sur devis » tant qu'elles ne sont pas chiffrées depuis le compte.
- Un prix `TTC` public n'est jamais converti en HT ni présenté comme un prix entreprise.
- Aucun prix n'est inventé : sans prix vérifié, `prix_eur` vaut `null` et `type_prix`
  vaut `sur_devis`.
- Les prix sont hors transport ADR, hors options et hors pose ; ils doivent être
  revalidés avant commande (date de relevé dans chaque offre).

## Mettre à jour

Le JSON est curaté à la main (pas de scraping pour ce catalogue : les fiches
constructeur et les offres pro ne sont pas toutes publiques). Workflow :

```bash
# 1. Éditer data/rack_batteries/catalog.json (specs et/ou sourcing.offres)
# 2. Valider + régénérer le CSV et la documentation
python3 scripts/render_rack_battery_catalog.py

# 3. Vérifier en CI que rien n'est désynchronisé (sans écrire)
python3 scripts/render_rack_battery_catalog.py --check

# 4. Optionnel : échouer si un modèle n'a encore aucune offre chiffrée
python3 scripts/render_rack_battery_catalog.py --check --strict
```

Le script vérifie notamment : unicité des `id`, cohérence `E = U × Ah`, capacité utile
`kWh × DOD`, `modules_min_5kva`, `bay_depth_min_mm`, hauteur en U, URL et type de prix
des offres, et le sha256 de l'archive source.

## Intégration dans l'app

- `src/CMakeLists.txt` embarque `catalog.json` dans les ressources Qt.
- `CatalogStore::loadBundledBatteries()` charge EVShop **puis** ce catalogue, avec
  `source = "rack"` ; `normalizeRackBattery()` calcule `price_eur`, `price_type`,
  `price_source`, `url` et `eur_per_kwh` à partir de la meilleure offre chiffrée
  (HT préféré, sinon TTC).
- Le dialogue « Catalogue batteries » filtre par source, affiche le prix entreprise,
  les caractéristiques rack (U, baie, courants, protocole, Victron) et les fournisseurs.

## Limites

- Aucune batterie n'a été testée physiquement ; les valeurs sont celles des fiches
  constructeur fournies.
- La compatibilité Victron reprend la base technique : elle ne remplace pas la
  validation du profil CAN et du paramétrage DVCC.
- Les capacités de la GP-SR1-PC300 varient selon la configuration (280–314 Ah) ;
  les valeurs retenues sont la borne basse, par prudence.
