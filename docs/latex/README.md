# Chaîne LaTeX des documents Open Solar Energy

Ce dossier contient le socle commun des documents produits en LaTeX :
le style maison (`ose-report.sty`), le script de compilation (`build.sh`) et
les fichiers de langue française nécessaires à la césure.

Il est utilisé par :

* [`docs/rapport-final/`](../rapport-final/) — rapport final d'étude
  photovoltaïque remis au client ;
* [`docs/cgv/`](../cgv/) — conditions générales de vente (CGV) de vente et
  pose d'une installation photovoltaïque.

## Compilation

Prérequis : une distribution TeX Live avec `pdflatex`, `fmtutil-user`,
`kpsewhich` et `pdfinfo` (Debian/Ubuntu : `texlive-latex-base`,
`texlive-latex-recommended`, `texlive-pictures`, `texlive-fonts-recommended`).

```bash
# depuis la racine du dépôt
docs/latex/build.sh docs/rapport-final/rapport-final.tex
docs/latex/build.sh docs/cgv/cgv-installation-pv.tex [sortie.pdf]
```

Le script :

1. construit, une seule fois et en cache dans `build/latex/texmf-var/`, un
   format `pdflatex` embarquant les **césures françaises** ;
2. compile le document en trois passes (sommaire, renvois, pagination) ;
3. copie le PDF final à côté de la source, ou à l'emplacement demandé ;
4. signale les références indéfinies et les débordements de boîtes.

Aucune installation système supplémentaire n'est requise : si `babel-french`
n'est pas installé, le dossier `texmf/` fournit les fichiers nécessaires via
`TEXMFHOME`/`TEXINPUTS`.

## Contenu

| Fichier | Rôle |
|---|---|
| `ose-report.sty` | style commun : couleurs, en-têtes/pieds, encadrés, tableaux, graphiques pgfplots, unités |
| `build.sh` | compilation en 3 passes + format césures françaises |
| `texmf/` | `babel-french` (LPPL) et motifs de césure français `hyph-fr` (hyph-utf8, LPPL/MPL) — copiés depuis TeX Live |

## Licence des fichiers TeX embarqués

Les fichiers de `texmf/` proviennent de TeX Live et conservent leurs licences
d'origine :

* `babel-french` — LaTeX Project Public License (LPPL) ;
* motifs de césure `hyph-utf8` / `hyph-fr` — LPPL / licence du projet
  hyph-utf8 (voir en-têtes des fichiers).

Ils sont embarqués uniquement pour permettre la compilation hors ligne sur une
installation TeX minimale.
