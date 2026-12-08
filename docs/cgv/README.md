# Conditions générales de vente — vente et pose d'une installation photovoltaïque

Modèle complet de **CGV** pour un installateur photovoltaïque, rédigé en
LaTeX et compilé en PDF avec la chaîne commune
[`docs/latex/`](../latex/).

> ⚠️ **Ce document est un modèle.** Il doit être adapté à l'entreprise réelle
> (identité, assurances, médiateur, pratiques commerciales) et **validé par un
> conseil juridique** avant d'être remis à des clients ou reproduit sur des
> devis. Les références légales citées doivent être vérifiées à la date
> d'utilisation : le droit de la consommation et les aides évoluent
> régulièrement.

## Contenu

| Fichier | Rôle |
|---|---|
| `cgv-installation-pv.tex` | source LaTeX des CGV (articles 1 à 21 + annexes) |
| `cgv-installation-pv.pdf` | version compilée |

Le document comprend :

* une page de garde avec les mentions d'identification de l'entreprise ;
* **« Conditions de vente essentielles »** : synthèse en dix points, conçue
  pour être jointe au devis ou remise avant signature ;
* un sommaire ;
* **21 articles** :
  1. objet et champ d'application ;
  2. documents contractuels et hiérarchie ;
  3. devis, commande et formation du contrat ;
  4. droit de rétractation (14 jours) ;
  5. prix et TVA (10 % / 20 %) ;
  6. aides financières et subventions ;
  7. modalités de paiement (acompte, échéancier, retard, réserve de propriété) ;
  8. obligations du Vendeur (normes, RGE, assurances, déchets) ;
  9. obligations du Client ;
  10. délais de réalisation ;
  11. raccordement au réseau et démarches administratives ;
  12. réception des travaux ;
  13. garanties (conformité, parfait achèvement, biennale, décennale, constructeur) ;
  14. production estimée et absence de garantie de production ;
  15. assurance et responsabilité ;
  16. propriété et transfert des risques ;
  17. force majeure ;
  18. données personnelles (RGPD) ;
  19. médiation de la consommation et litiges ;
  20. droit applicable et juridiction ;
  21. dispositions diverses ;
* **annexes** : formulaire type de rétractation, attestation TVA à taux réduit,
  acte d'acceptation des CGV (signatures).

## Personnaliser avant utilisation

Tous les champs à compléter sont regroupés en tête de `cgv-installation-pv.tex` :

```latex
\newcommand{\CgvVendor}{[RAISON SOCIALE À COMPLÉTER]}
\newcommand{\CgvForm}{[FORME JURIDIQUE]}
\newcommand{\CgvSiret}{[SIRET]}
\newcommand{\CgvRcs}{[RCS / RNE]}
\newcommand{\CgvTva}{[N° TVA INTRACOM.]}
\newcommand{\CgvAddress}{[ADRESSE DU SIÈGE]}
\newcommand{\CgvPhone}{[TÉLÉPHONE]}
\newcommand{\CgvEmail}{[E-MAIL]}
\newcommand{\CgvWeb}{[SITE INTERNET]}
\newcommand{\CgvCapital}{[CAPITAL SOCIAL]}
\newcommand{\CgvRge}{[QUALIFICATION RGE + N°]}
\newcommand{\CgvInsurer}{[ASSUREUR]}, \newcommand{\CgvPolicy}{[N° POLICE]}
\newcommand{\CgvMediator}{[MÉDIATEUR DE LA CONSOMMATION]}
\newcommand{\CgvMediatorUrl}{[SITE DU MÉDIATEUR]}
```

Puis adapter, si nécessaire, les clauses aux pratiques de l'entreprise
(échéancier de paiement, durée de validité du devis, exclusions de garantie,
coordonnées du médiateur).

## Compilation

```bash
docs/latex/build.sh docs/cgv/cgv-installation-pv.tex
```

## Points de vigilance juridique

* **Droit de rétractation** : le régime applicable dépend des modalités de
  conclusion du contrat (hors établissement, à distance, au magasin) et de la
  nature des travaux ; la clause prévoit le délai de 14 jours pour les contrats
  conclus hors établissement ou à distance, avec formulaire annexé. Faire
  confirmer ce point par un juriste au regard de l'activité réelle.
* **TVA à taux réduit** : subordonnée aux conditions de l'article 279-0 bis du
  CGI (logement achevé depuis plus de deux ans, travaux éligibles, attestation
  du client). La TVA à 20 % s'applique à défaut.
* **Aides** : la prime à l'autoconsommation, les CEE et les autres dispositifs
  évoluent ; le montant et l'éligibilité doivent être vérifiés à la date de la
  demande. Les CGV prévoient une clause d'ajustement.
* **Garanties** : les garanties légales (conformité, parfait achèvement,
  biennale, décennale) s'appliquent de plein droit et ne peuvent être limitées
  par les CGV. Les garanties constructeur dépendent des fiches techniques.
* **Médiateur de la consommation** : l'adhésion à un dispositif de médiation est
  obligatoire pour les professionnels vendant à des consommateurs ; renseigner
  le médiateur compétent.
* **Assurance décennale** : obligation d'assurance et de justification
  (articles L. 241-1 et suivants du Code des assurances).
