# Rapport final d'étude photovoltaïque

Rapport client remis à l'issue d'une étude : contexte, site et ressource
solaire, consommation, solution technique, méthodologie, production attendue,
bilan économique, bénéfices environnementaux, risques, mise en œuvre et renvoi
aux conditions de vente.

Le document est écrit en **LaTeX** et compilé en **PDF** avec la chaîne commune
[`docs/latex/`](../latex/).

## Fichiers

| Fichier | Rôle |
|---|---|
| `rapport-final.tex` | trame du rapport (sections, encadrés, tableaux, graphiques) |
| `donnees-exemple.tex` | **jeu de démonstration** (projet anonymisé) livré avec le dépôt |
| `rapport-final.pdf` | exemple compilé à partir de `donnees-exemple.tex` |
| `donnees.tex` | données du projet, **générées** (non versionné) |
| `build/` | rapports générés à partir des projets réels (non versionné) |

La trame charge automatiquement `donnees.tex` s'il existe, sinon
`donnees-exemple.tex` :

```latex
\IfFileExists{donnees.tex}{\input{donnees.tex}}{\input{donnees-exemple.tex}}
```

## Générer le rapport d'un projet

Le script [`scripts/generate_report_tex.py`](../../scripts/generate_report_tex.py)
lit un projet Open Solar Energy (export JSON de l'application, ou base de
projets locale) et écrit `donnees.tex`, puis compile.

```bash
# lister les projets disponibles dans l'application
python3 scripts/generate_report_tex.py --list

# générer + compiler le rapport d'un projet (données réelles, PDF dans build/)
python3 scripts/generate_report_tex.py --project "Voisine" --build

# depuis un export JSON (bouton « Export JSON » de l'onglet Devis)
python3 scripts/generate_report_tex.py --json mon_projet.json --build

# exemple publiable : nom du client et site masqués
python3 scripts/generate_report_tex.py --project "Voisine" --anonymize \
    -o docs/rapport-final/donnees-exemple.tex
docs/latex/build.sh docs/rapport-final/rapport-final.tex
```

Options utiles :

* `--project <nom|id>` : recherche par identifiant, nom exact ou fragment ;
* `--store <fichier>` : base de projets (par défaut
  `~/.local/share/OpenSolarEnergy/OpenSolarEnergy/projects_backup.json`) ;
* `--json <fichier>` : projet exporté ;
* `--out <donnees.tex>` : fichier de données à produire ;
* `--date AAAA-MM-JJ` : date du rapport ;
* `--anonymize` : masque le nom du client et le site (exemple publiable) ;
* `--build [--pdf fichier]` : compile le PDF (archivé dans `build/`, données
  archivées à côté sous `donnees-<projet>.tex`).

## Données utilisées

Le générateur exploite, lorsqu'ils sont disponibles :

* l'identité du projet et du client (`name`, `client`, `location`) ;
* la configuration (`formState` : puissance, modules, onduleur, stockage,
  inclinaison, azimut, coût) ;
* les résultats de simulation (`sizingResult.best`, `pvsystBalances`,
  `hourlyResult`, `pvgisPvcalc`, `siteSurvey`, `terrain`) ;
* le devis (`quoteLines`, `quoteMeta`) pour la partie commerciale ;
* les projets **hors réseau** : `hourlyYear` et
  `calcResults.offgrid.economic` (production, couverture, autonomie, stockage).

Les valeurs absentes sont remplacées par `--` ou par un texte explicite ; un
bandeau d'alerte s'affiche si le devis et les résultats ne portent pas sur la
même configuration (détection automatique).

## Personnaliser

* **Installateur** : les champs `\Dvendor`, `\DvendorSiret`, `\DvendorRge`
  sont générés depuis `quoteMeta.installer` ; tant qu'ils sont vides, le
  rapport affiche `[À COMPLÉTER]`. Ils peuvent aussi être saisis directement
  dans `donnees.tex` (ou `donnees-exemple.tex`).
* **Textes** : les sections rédactionnelles sont dans `rapport-final.tex` ;
  les valeurs sont des macros `\D...` définies dans le fichier de données.
* **Date et référence** : générées automatiquement (`ETU-AAAAMMJJ-XXX`).

## Remarques

* Le rapport est un document d'**aide à la décision** : il ne remplace ni le
  devis signé ni les conditions générales de vente, auxquels il renvoie.
* Ne pas versionner les rapports de clients réels : `donnees.tex` et `build/`
  sont ignorés par Git.
* La compilation requiert la chaîne décrite dans
  [`docs/latex/README.md`](../latex/README.md).
