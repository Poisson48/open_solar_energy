#!/usr/bin/env python3
"""Valide le catalogue batteries rack 48 V, puis génère le CSV et la documentation.

Source de vérité : data/rack_batteries/catalog.json
Sorties générées :
  - data/rack_batteries/catalog.csv
  - docs/CATALOGUE-BATTERIES-RACK-48V.md

Usage :
    python3 scripts/render_rack_battery_catalog.py            # valide puis écrit
    python3 scripts/render_rack_battery_catalog.py --check    # valide + vérifie que
                                                             # les sorties sont à jour
    python3 scripts/render_rack_battery_catalog.py --strict   # échoue aussi si un
                                                             # modèle n'a aucune offre chiffrée
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import io
import json
import math
import sys
from datetime import date
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DATA_DIR = ROOT / "data" / "rack_batteries"
CATALOG = DATA_DIR / "catalog.json"
CSV_OUT = DATA_DIR / "catalog.csv"
MD_OUT = ROOT / "docs" / "CATALOGUE-BATTERIES-RACK-48V.md"

TYPE_PRIX = {"HT", "TTC", "sur_devis"}
CONFIANCE = {"haute", "moyenne", "basse"}
REQUIRED_ITEM_FIELDS = [
    "id", "brand", "model", "name", "family", "form", "chemistry", "topology",
    "voltage_nominal_v", "voltage_min_v", "voltage_max_v", "absorption_voltage_v",
    "cutoff_voltage_v", "capacity_ah", "energy_kwh", "dod_pct", "energy_usable_kwh",
    "charge_current_max_a", "discharge_current_max_a", "peak_current_a",
    "peak_duration_s", "width_mm", "depth_mm", "height_mm", "rack_u", "mass_kg",
    "bus_protocols", "victron_compat", "max_parallel", "bay_depth_min_mm",
    "modules_min_5kva", "charger", "inverter", "bms_recommendation", "protection",
    "verdict", "battery_emulator", "notes", "sourcing",
]


# ── Formatage ────────────────────────────────────────────────────────────────
def fnum(v, nd: int = 1) -> str:
    if v is None:
        return "—"
    s = f"{v:,.{nd}f}"
    return s.replace(",", " ").replace(".", ",")


def fint(v) -> str:
    if v is None:
        return "—"
    return f"{int(round(v)):,}".replace(",", " ")


def feur(v) -> str:
    if v is None:
        return "—"
    return f"{int(round(v)):,}".replace(",", " ") + " €"


def esc(v) -> str:
    return str(v).replace("|", "\\|").replace("\n", " ").strip()


def table(headers, rows) -> str:
    out = ["| " + " | ".join(headers) + " |"]
    out.append("|" + "|".join(["---"] * len(headers)) + "|")
    for row in rows:
        out.append("| " + " | ".join(esc(c) for c in row) + " |")
    return "\n".join(out)


def best_offer(item) -> dict | None:
    """Meilleure offre chiffrée : HT d'abord, sinon TTC, au prix le plus bas."""
    offers = ((item.get("sourcing") or {}).get("offres")) or []
    priced = [o for o in offers
              if isinstance(o.get("prix_eur"), (int, float)) and o["prix_eur"] > 0]
    ht = [o for o in priced if o.get("type_prix") == "HT"]
    pool = ht or priced
    if not pool:
        return None
    return min(pool, key=lambda o: o["prix_eur"])


def price_label(offer: dict | None) -> str:
    if not offer or offer.get("prix_eur") is None:
        return "Sur devis"
    return f"{feur(offer.get('prix_eur'))} {offer.get('type_prix', '')}".strip()


def link(url: str, label: str) -> str:
    return f"[{label}]({url})" if url else "—"


# ── Validation ───────────────────────────────────────────────────────────────
def validate(cat: dict) -> tuple[list[str], list[str]]:
    errors: list[str] = []
    warnings: list[str] = []

    if cat.get("schema") != "ose.rack.batteries/1":
        errors.append(f"schéma inattendu : {cat.get('schema')!r}")
    items = cat.get("items")
    if not isinstance(items, list):
        errors.append("'items' doit être une liste")
        return errors, warnings
    if cat.get("count") != len(items):
        errors.append(f"count={cat.get('count')} ≠ {len(items)} items")

    rules = cat.get("rules") or {}
    topologies = rules.get("topologies") or {}
    i5 = rules.get("onduleur_5kva_current_a", 112)
    margin = rules.get("bay_depth_margin_mm", 100)

    src = cat.get("source_file")
    if src:
        src_path = ROOT / src
        if not src_path.is_file():
            errors.append(f"archive source introuvable : {src}")
        elif cat.get("source_sha256"):
            digest = hashlib.sha256(src_path.read_bytes()).hexdigest()
            if digest != cat["source_sha256"]:
                errors.append(
                    f"sha256 de l'archive source incohérent ({digest[:12]}… ≠ "
                    f"{cat['source_sha256'][:12]}…)"
                )

    seen: set[str] = set()
    for idx, item in enumerate(items):
        tag = item.get("id") or f"item#{idx}"
        missing = [f for f in REQUIRED_ITEM_FIELDS if f not in item]
        for field in missing:
            errors.append(f"{tag}: champ manquant '{field}'")
        if tag in seen:
            errors.append(f"{tag}: id dupliqué")
        seen.add(tag)
        if missing:
            continue

        topo = item["topology"]
        if topo not in topologies:
            errors.append(f"{tag}: topologie inconnue {topo!r}")
            continue
        rules_topo = topologies[topo]
        nominal, ah, kwh = item["voltage_nominal_v"], item["capacity_ah"], item["energy_kwh"]
        dod, usable = item["dod_pct"], item["energy_usable_kwh"]
        if not (0 < dod <= 100):
            errors.append(f"{tag}: dod_pct hors bornes ({dod})")
        if abs(kwh - nominal * ah / 1000.0) > 0.05:
            errors.append(
                f"{tag}: incohérence E = U×Ah ({kwh} kWh ≠ {nominal} V × {ah} Ah / 1000)"
            )
        if abs(usable - kwh * dod / 100.0) > 0.011:
            errors.append(f"{tag}: incohérence capacité utile ({usable} vs {kwh}×{dod}%)")
        if item.get("energy_usable_kwh_range"):
            lo, hi = item["energy_usable_kwh_range"]
            if (abs(lo - usable) > 0.011
                    or abs(hi - item["energy_kwh_range"][1] * dod / 100.0) > 0.011):
                errors.append(f"{tag}: plage de capacité utile incohérente")
        if not (item["voltage_min_v"] < nominal <= item["voltage_max_v"]):
            errors.append(f"{tag}: fenêtre de tension incohérente")
        abs_v = item["absorption_voltage_v"]
        cut_v = item["cutoff_voltage_v"]
        if (not isinstance(abs_v, list) or len(abs_v) != 2
                or not (item["voltage_min_v"] <= min(abs_v) <= max(abs_v) <= item["voltage_max_v"])):
            errors.append(f"{tag}: plage d'absorption hors fenêtre")
        if (not isinstance(cut_v, list) or len(cut_v) != 2
                or not (item["voltage_min_v"] <= min(cut_v) <= max(cut_v) <= item["voltage_max_v"])):
            errors.append(f"{tag}: plage de coupure hors fenêtre")
        n5 = math.ceil(i5 / item["discharge_current_max_a"])
        if item["modules_min_5kva"] != n5:
            errors.append(f"{tag}: modules_min_5kva={item['modules_min_5kva']} ≠ {n5}")
        if item["bay_depth_min_mm"] != item["depth_mm"] + margin:
            errors.append(f"{tag}: bay_depth_min_mm incohérent")
        if item["form"] == "module rack" and item["rack_u"] is not None:
            if abs(item["rack_u"] * 44.45 - item["height_mm"]) > 5:
                errors.append(f"{tag}: hauteur {item['height_mm']} mm incohérente avec {item['rack_u']} U")
        for field in ("width_mm", "depth_mm", "height_mm", "mass_kg", "max_parallel",
                      "peak_current_a", "peak_duration_s"):
            if not isinstance(item[field], (int, float)) or item[field] <= 0:
                errors.append(f"{tag}: {field} doit être > 0")
        if not isinstance(item["bus_protocols"], list) or not item["bus_protocols"]:
            errors.append(f"{tag}: bus_protocols vide")
        if not isinstance(item["notes"], list) or not item["notes"]:
            warnings.append(f"{tag}: aucune note")
        if item.get("source") != "rack":
            warnings.append(f"{tag}: source != 'rack'")

        sourcing = item["sourcing"]
        offers = sourcing.get("offres")
        if not isinstance(offers, list):
            errors.append(f"{tag}: sourcing.offres doit être une liste")
            continue
        priced_offers = [o for o in offers
                         if isinstance(o.get("prix_eur"), (int, float)) and o["prix_eur"] > 0]
        expected_status = "documente" if priced_offers else ("partiel" if offers else "a_documenter")
        if sourcing.get("status") != expected_status:
            errors.append(f"{tag}: sourcing.status={sourcing.get('status')!r} ≠ {expected_status!r}")
        if not isinstance(sourcing.get("note_rexel"), str) or not sourcing.get("note_rexel"):
            warnings.append(f"{tag}: sourcing.note_rexel manquant")
        if "verification" in item and not isinstance(item["verification"], str):
            errors.append(f"{tag}: 'verification' doit être une chaîne")
        if not offers:
            warnings.append(f"{tag}: aucune offre d'achat documentée")
            continue
        for offer in offers:
            four = offer.get("fournisseur", "?")
            if offer.get("type_prix") not in TYPE_PRIX:
                errors.append(f"{tag}/{four}: type_prix invalide {offer.get('type_prix')!r}")
            if not str(offer.get("url", "")).startswith("http"):
                errors.append(f"{tag}/{four}: URL invalide")
            if offer.get("confiance") not in CONFIANCE:
                errors.append(f"{tag}/{four}: confiance invalide")
            price = offer.get("prix_eur")
            if price is not None and (not isinstance(price, (int, float)) or price <= 0):
                errors.append(f"{tag}/{four}: prix_eur invalide")
            if offer.get("type_prix") in {"HT", "TTC"} and price is None:
                errors.append(f"{tag}/{four}: type_prix={offer['type_prix']} sans prix")
            if offer.get("type_prix") == "sur_devis" and price is not None:
                errors.append(f"{tag}/{four}: 'sur_devis' ne doit pas porter de prix")

    if not seen:
        errors.append("catalogue vide")

    accessories = cat.get("accessories") or []
    for idx, acc in enumerate(accessories):
        tag = f"accessoire#{idx}"
        if not str(acc.get("url", "")).startswith("http"):
            errors.append(f"{tag}: URL invalide")
        if acc.get("type_prix") not in TYPE_PRIX:
            errors.append(f"{tag}: type_prix invalide {acc.get('type_prix')!r}")
        if acc.get("prix_eur") is not None and acc.get("type_prix") == "sur_devis":
            errors.append(f"{tag}: 'sur_devis' ne doit pas porter de prix")
        if acc.get("type_prix") in {"HT", "TTC"} and acc.get("prix_eur") is None:
            errors.append(f"{tag}: type_prix={acc.get('type_prix')} sans prix")

    rexel = cat.get("rexel") or {}
    for idx, eq in enumerate(rexel.get("equivalents") or []):
        tag = f"rexel.equivalent#{idx}"
        if not str(eq.get("url", "")).startswith("http"):
            errors.append(f"{tag}: URL invalide")
        if not eq.get("sku"):
            errors.append(f"{tag}: sku manquant")

    # résumé sourcing
    missing = [i["model"] for i in items if not ((i.get("sourcing") or {}).get("offres"))]
    if missing:
        warnings.append(
            f"sourcing : {len(missing)}/{len(items)} modèles sans offre documentée "
            f"({', '.join(missing[:6])}{'…' if len(missing) > 6 else ''})"
        )
    return errors, warnings


# ── Rendu Markdown ───────────────────────────────────────────────────────────
def render_md(cat: dict) -> str:
    items = cat["items"]
    rules = cat.get("rules") or {}
    rule_topo = rules.get("topologies") or {}
    i5 = rules.get("onduleur_5kva_current_a", 112)
    std_bay = rules.get("bay_depth_standard_mm", 600)
    large_bay = rules.get("bay_depth_large_mm", 800)

    n15 = sum(1 for i in items if i["topology"] == "15S")
    n16 = len(items) - n15
    rackables = sum(1 for i in items if i["form"] == "module rack")
    min_kwh = min(i["energy_kwh"] for i in items)
    max_kwh = max(i["energy_kwh_range"][1] if i.get("energy_kwh_range") else i["energy_kwh"]
                  for i in items)
    deepest = max(items, key=lambda i: i["depth_mm"])
    available = [i for i in items if (i.get("sourcing") or {}).get("offres")]

    lines: list[str] = []
    add = lines.append
    add(f'# Catalogue batteries rack 19" & empilables 48 V / 51,2 V — {len(items)} références')
    add("")
    add("**Base de données technique, règles de dimensionnement et sourcing professionnel "
        "des batteries LiFePO4 basse tension au format rack 19\" ou empilable.**")
    add("")
    add(f"- **Source technique :** base fournie le {cat.get('updated_at', '—')} — archive "
        f"[`{Path(cat['source_file']).name}`](../{cat['source_file']}) "
        f"(sha256 `{cat.get('source_sha256', '—')}`)")
    add("- **Données structurées :** [`catalog.json`](../data/rack_batteries/catalog.json) · "
        "[`catalog.csv`](../data/rack_batteries/catalog.csv)")
    add("- **Prix :** entreprise **HT**, hors transport ADR, hors options et hors pose "
        "(voir §3). Un prix public TTC éventuel est signalé `TTC` et ne vaut pas offre pro.")
    add("- **Génération :** `python3 scripts/render_rack_battery_catalog.py` — "
        "`--check` valide le JSON et vérifie que ce document et le CSV sont à jour.")
    add("- **Catalogue complémentaire :** "
        "[catalogue batteries EVShop (80 références)](CATALOGUE-BATTERIES-EVSHOP.md).")
    add("")
    add("> ⚠️ Document généré depuis `catalog.json` : ne pas éditer à la main. "
        "Les prix et disponibilités doivent être revalidés auprès du fournisseur avant commande. "
        "Aucun produit n'a été testé physiquement.")
    add("")

    # 0. En un coup d'œil
    add("## 0. En un coup d'œil")
    add("")
    add(f"- **{len(items)} références** : {n15} en topologie **15S (48,0 V)** et {n16} en "
        f"**16S (51,2 V)** ; {rackables} modules rack 19\", les autres empilables ou en armoire.")
    add(f"- **Capacités :** de {fnum(min_kwh, 2)} kWh à {fnum(max_kwh, 2)} kWh bruts ; "
        f"module le plus profond : {deepest['model']} ({deepest['depth_mm']} mm).")
    add("- **Topologies strictement séparées :** un module 15S et un module 16S ne doivent "
        "jamais partager le même bus DC.")
    add(f"- **Deux contraintes dimensionnantes** au-delà de la capacité : le **courant continu** "
        f"(≥ {i5} A pour un onduleur 5 kVA) et la **profondeur de baie** "
        f"(≤ {std_bay - 100} mm pour une baie {std_bay} mm, sinon {large_bay} mm).")
    priced_models = sum(1 for i in items
                        if any(isinstance(o.get("prix_eur"), (int, float)) and o["prix_eur"] > 0
                               for o in (i.get("sourcing") or {}).get("offres") or []))
    ht_models = sum(1 for i in items
                    if any(o.get("type_prix") == "HT"
                           for o in (i.get("sourcing") or {}).get("offres") or []))
    no_offer = sum(1 for i in items if not (i.get("sourcing") or {}).get("offres"))
    add(f"- **Sourcing :** {priced_models}/{len(items)} références ont au moins une offre "
        f"chiffrée ({ht_models} avec un prix HT entreprise) ; {no_offer} restent à sourcer. "
        "Rexel ne référence aucune des 20 marques en propre (§3.2).")
    add("")
    add("### 0.1 Règles de choix rapides")
    add("")
    add(table(
        ["Besoin", "Références à regarder en premier", "Pourquoi"],
        [
            ["Baie 600 mm standard",
             "Pylontech US2000C / US3000C / US5000, Dyness B4850 / B3",
             "Profondeur ≤ 500 mm, check mécanique immédiat."],
            ["Meilleur courant pour 5 kVA",
             "Pylontech US5000 (80 A), ZYC SIMPO 5000 (100 A), Pytes E-Box (100 A), "
             "Gobel PC200/PC300 (150/200 A)",
             "Nombre de modules nécessaire réduit (règle §2.2)."],
            ["Meilleur ratio utile / brut",
             "Pylontech US2000C/US3000C/US5000 et ZYC SIMPO 5000 (DOD 95 %)",
             "4,56–4,86 kWh utiles pour un module 5 kWh."],
            ["Écosystème Victron certifié",
             "Pylontech, Pytes, BYD (Type A)",
             "Câble VE.Can → CAN-bus BMS Type A + DVCC documenté."],
            ["Très grosse capacité en rack",
             "Gobel GP-SR1-PC200 / PC300 (capacités à confirmer, §1.3), "
             "BYD Battery-Box LVL 15.4 (15,36 kWh)",
             "Baie 800 mm et soutien mécanique latéral obligatoires."],
            ["Site froid / non chauffé",
             "Pytes V5 / V5° (chauffante)",
             "Self-heating intégré."],
        ],
    ))
    add("")

    # 1. Spécifications
    add("## 1. Spécifications techniques")
    add("")
    add("### 1.1 Caractéristiques électriques")
    add("")
    rows = []
    for i in items:
        rows.append([
            i["brand"], f"**{i['model']}**", i["topology"],
            f"{fnum(i['voltage_nominal_v'])} V",
            (f"{fint(i['capacity_ah_range'][0])}–{fint(i['capacity_ah_range'][1])} Ah"
             if i.get("capacity_ah_range") else f"{fint(i['capacity_ah'])} Ah"),
            (f"{fnum(i['energy_kwh_range'][0], 2)}–{fnum(i['energy_kwh_range'][1], 2)}"
             if i.get("energy_kwh_range") else fnum(i["energy_kwh"], 2)),
            f"{fint(i['dod_pct'])} %",
            (f"{fnum(i['energy_usable_kwh_range'][0], 2)}–"
             f"{fnum(i['energy_usable_kwh_range'][1], 2)}"
             if i.get("energy_usable_kwh_range") else fnum(i["energy_usable_kwh"], 2)),
            f"{fint(i['charge_current_max_a'])} A",
            f"{fint(i['discharge_current_max_a'])} A",
            f"{fint(i['peak_current_a'])} A ({fint(i['peak_duration_s'])} s)",
            fint(i["max_parallel"]),
            " / ".join(i["bus_protocols"]),
        ])
    add(table(
        ["Marque", "Modèle", "Topo.", "Tension", "Capacité", "kWh brut", "DOD",
         "kWh utiles", "I charge max", "I décharge max", "I crête", "Parallèle max", "Bus"],
        rows,
    ))
    add("")
    add("### 1.2 Mécanique, baie et intégration")
    add("")
    rows = []
    for i in items:
        rows.append([
            f"**{i['model']}**",
            f"{i['width_mm']} × {i['depth_mm']} × {i['height_mm']}",
            f"{fnum(i['rack_u'])} U" if i["rack_u"] else "—",
            f"{fnum(i['mass_kg'])} kg",
            f"{i['bay_depth_min_mm']} mm"
            + ("" if i["depth_mm"] <= std_bay - 100 else f" → baie {large_bay}"),
            fint(i["modules_min_5kva"]),
            i["victron_compat"],
            i.get("victron_cable") or "—",
        ])
    add(table(
        ["Modèle", "L × P × H (mm)", "Hauteur", "Masse", "Profondeur baie min",
         f"Modules min 5 kVA ({i5} A)", "Compatibilité Victron", "Câble BMS-CAN"],
        rows,
    ))
    add("")
    verifs = [(i["model"], i["verification"]) for i in items if i.get("verification")]
    if verifs:
        add("### 1.3 Vérifications terrain (écarts avec la base initiale)")
        add("")
        for model, text in verifs:
            add(f"- **{model}** — {text}")
        add("")

    # 2. Règles métier
    add("## 2. Règles métier pour le moteur de dimensionnement")
    add("")
    add("Ces règles sont reprises de la base technique fournie ; elles sont aussi exposées "
        "en JSON dans `rules` pour un futur moteur de dimensionnement.")
    add("")
    add("### 2.1 Séparation stricte des topologies 15S / 16S")
    add("")
    add("| Topologie | Tension nominale | Charge / absorption | Coupure basse |")
    add("|---|---|---|---|")
    for topo in ("15S", "16S"):
        t = rule_topo.get(topo) or {}
        abs_v = t.get("absorption_voltage_v") or []
        cut_v = t.get("cutoff_voltage_v") or []
        add(f"| **{topo}** | {fnum(t.get('nominal_v'))} V | "
            f"{fnum(min(abs_v))}–{fnum(max(abs_v))} V | "
            f"{fnum(min(cut_v))}–{fnum(max(cut_v))} V |")
    add("")
    add("**Contrainte logicielle :** interdire strictement l'association en parallèle d'un "
        "module 15S et d'un module 16S sur le même bus DC.")
    add("")
    add("### 2.2 Dimensionnement du courant DC (C-rate)")
    add("")
    add("Courant maximal requis par l'onduleur :")
    add("")
    add("```")
    add(f"I_onduleur_max = P_onduleur_VA / (η_onduleur × U_batterie_min)   →   {i5} A pour 5 kVA à 48 V")
    add("```")
    add("")
    add("Condition de validation :")
    add("")
    add("```")
    add("N_modules × I_décharge_continu_module ≥ I_onduleur_max")
    add("```")
    add("")
    add("La colonne « Modules min 5 kVA » du tableau §1.2 applique exactement cette règle "
        f"avec {i5} A. Exemples : Pylontech US2000C (25 A) → 5 modules ; Pylontech US5000 "
        "(80 A) → 2 modules ; Gobel PC300 (200 A) → 1 module.")
    add("")
    add("### 2.3 Dimensionnement mécanique de la baie 19\"")
    add("")
    add("```")
    add("P_baie_min = P_module + 100 mm")
    add("    100 mm = dégagement façade (connecteurs Amphenol / borniers M8, rayon de courbure")
    add("    des câbles 25–35 mm²)")
    add("")
    add("H_baie_U = ceil(N_modules × (H_module_U + 0,5 U_ventilation)) + 4 U_distribution_DC")
    add("    4 U = jeu de barres type Victron Lynx Distributor + sectionneur DC")
    add("```")
    add("")
    add(f"- Une baie standard de **{std_bay} mm** accepte les modules jusqu'à **500 mm** de "
        f"profondeur ; au-delà, imposer une baie de **{large_bay} mm** minimum.")
    add("- **Charge mécanique :** glissières ou cornières de support latérales dès que le poids "
        "unitaire dépasse **25 kg** — ne jamais fixer uniquement par les oreilles avant.")
    add("")
    add("### 2.4 Câblage parallèle, busbar et communication BMS-CAN")
    add("")
    add("- **Limite par paire de câbles Amphenol** (Pylontech / Dyness / Pytes) : **100 A ou "
        "120 A continus** par paire de câbles 25 ou 35 mm².")
    add("- **Règle de division sur busbar :** dès que le courant total du parc dépasse **100 A** "
        "ou à partir de **3–4 modules en parallèle**, ramener au minimum **2 paires de câbles de "
        "longueur strictement identique** (une depuis le haut de la chaîne, une depuis le bas) "
        "vers un jeu de barres commun protégé par des fusibles **MEGA-fuse 80 V DC** individuels.")
    add("- **Communication BMS-CAN avec Victron** (Cerbo GX / MultiPlus-II GX) : câble "
        "**VE.Can to CAN-bus BMS Type A** pour Pylontech, Pytes et BYD, puis activer **DVCC** "
        "dans Venus OS.")
    add("")

    # 3. Sourcing
    add("## 3. Achat professionnel & prix entreprise")
    add("")
    add("### 3.1 Principe et méthode")
    add("")
    add("- **Rexel est prioritaire** (« on privilégie Rexel comme toujours »). Les prix "
        "professionnels Rexel sont réservés aux comptes pro : le site public expose la "
        "référence, le statut et la disponibilité, mais **pas le prix**.")
    add("- Les autres distributeurs sont relevés à titre de comparaison ; un prix `TTC` est "
        "un prix public, pas un prix entreprise. Aucun prix n'est extrapolé ni converti de "
        "TTC en HT : seuls les prix HT explicitement affichés sont marqués `HT`.")
    add("- Un prix manquant donne `sur_devis` (jamais une estimation). Les prix sont hors "
        "transport ADR, hors options et hors pose ; revalider avant commande.")
    add(f"- Relevé du {cat.get('updated_at', '—')}. Méthode : pages produits publiques + API "
        "catalogue Rexel, pas de scraping authentifié.")
    add("")

    rexel = cat.get("rexel") or {}
    add("### 3.2 Rexel — couverture réelle")
    add("")
    add(f"- **Statut :** {rexel.get('statut', '—')}")
    add(f"- **Prix :** {rexel.get('note_prix', '—')}")
    add(f"- **Périmètre vérifié :** `{rexel.get('categorie_stockage', '—')}`. Accès : "
        "<https://www.rexel.fr/frx/search?text=> puis fiche `/frx/p/<sku>` ; le chiffrage "
        "entreprise se fait dans l'espace client pro ou auprès de l'agence.")
    add("")
    equiv = rexel.get("equivalents") or []
    if equiv:
        add("**Équivalents 48/51,2 V disponibles chez Rexel** (hors base technique, à qualifier "
            "techniquement) :")
        add("")
        add(table(
            ["Produit Rexel", "SKU", "Statut", "Prix pro", "Lien", "Note"],
            [[e.get("nom", "—"), e.get("sku", "—"), e.get("statut", "—"), "Sur devis",
              link(e.get("url", ""), "fiche"), e.get("note", "—")]
             for e in equiv],
        ))
        add("")
    rexel_rows = []
    not_covered = []
    for i in items:
        sourcing = i.get("sourcing") or {}
        if "Non référencé" in (sourcing.get("note_rexel") or ""):
            not_covered.append(i["model"])
        for offer in sourcing.get("offres") or []:
            if (offer.get("fournisseur") or "").lower() != "rexel":
                continue
            rexel_rows.append([
                i["model"], offer.get("sku", "—"),
                offer.get("reference_fournisseur", "—"),
                offer.get("disponibilite", "—"),
                price_label(offer),
                link(offer.get("url"), "Rexel"),
            ])
    if rexel_rows:
        add("**Références Rexel existantes (déstockage / sur devis) :**")
        add("")
        add(table(["Modèle", "SKU Rexel", "Réf. fournisseur", "Statut", "Prix pro", "Lien"],
                  rexel_rows))
        add("")
    if not_covered:
        add(f"**Références non couvertes par Rexel ({len(not_covered)}/{len(items)}) :** "
            + ", ".join(not_covered) + ". Le détail et les alternatives sont au §3.4.")
        add("")

    rexel = None
    other_rows = []
    for i in items:
        for offer in (i.get("sourcing") or {}).get("offres") or []:
            if (offer.get("fournisseur") or "").lower() == "rexel":
                continue
            other_rows.append([
                i["model"], offer.get("fournisseur", "—"),
                price_label(offer),
                offer.get("type_prix", "—"),
                offer.get("disponibilite", "—"),
                "oui" if offer.get("compte_pro_requis") else "non",
                link(offer.get("url"), "fiche"),
            ])
    add("### 3.3 Autres distributeurs professionnels (comparatif)")
    add("")
    if other_rows:
        add(table(["Modèle", "Fournisseur", "Prix", "Type", "Dispo.", "Compte pro", "Lien"],
                  other_rows))
    else:
        add("_Aucune offre chiffrée hors Rexel relevée à ce jour._")
    add("")

    add("### 3.4 Détail des offres par référence")
    add("")
    for i in items:
        sourcing = i.get("sourcing") or {}
        offers = sourcing.get("offres") or []
        add(f"**{i['model']}** — statut sourcing : `{sourcing.get('status', '—')}`")
        add("")
        for offer in offers:
            add(f"- {offer.get('fournisseur', '—')} — {price_label(offer)} · "
                f"{offer.get('disponibilite', '—')} · "
                f"{'compte pro requis' if offer.get('compte_pro_requis') else 'sans compte'} · "
                f"{link(offer.get('url'), 'fiche')}")
            if offer.get("note"):
                add(f"  - _{offer['note']}_")
        if not offers:
            add("- Aucune offre chiffrée à ce jour.")
        if sourcing.get("note_rexel"):
            add(f"- **Rexel :** {sourcing['note_rexel']}")
        if sourcing.get("note"):
            add(f"- **Synthèse :** {sourcing['note']}")
        add("")

    unless = [i for i in items if not (i.get("sourcing") or {}).get("offres")]
    if unless:
        add("### 3.5 Références sans offre documentée")
        add("")
        for i in unless:
            note = (i.get("sourcing") or {}).get("note") or ""
            add(f"- **{i['model']}** — {note or 'Aucune offre identifiée.'}")
        add("")

    accessories = cat.get("accessories") or []
    if accessories:
        add("### 3.6 Accessoires (baies, busbar, fusibles)")
        add("")
        add(table(
            ["Besoin", "Fournisseur", "Produit", "Prix", "Lien", "Note"],
            [[a.get("besoin", "—"), a.get("fournisseur", "—"), a.get("nom", "—"),
              price_label(a) if a.get("prix_eur")
              else ("Sur devis" if a.get("type_prix") == "sur_devis" else "—"),
              link(a.get("url", ""), "fiche"), a.get("note", "—")]
             for a in accessories],
        ))
        add("")

    caveat = cat.get("sourcing_caveat")
    if caveat:
        add("### 3.7 Sources non vérifiées")
        add("")
        add(caveat)
        add("")

    # 4. Intégration app
    add("## 4. Intégration dans l'application")
    add("")
    add("- `data/rack_batteries/catalog.json` est embarqué dans les ressources Qt "
        "(`src/CMakeLists.txt`) et fusionné avec le catalogue EVShop par "
        "`CatalogStore::loadBundledBatteries()`, avec `source = \"rack\"`.")
    add("- Le dialogue **Catalogue batteries** affiche la source, les prix entreprise HT, les "
        "caractéristiques rack (U, profondeur de baie, courants, protocole, compatibilité "
        "Victron) et les fournisseurs. Un filtre permet de n'afficher que le rack 48 V.")
    add("- Champs dérivés calculés à partir du JSON : `energy_usable_kwh`, `modules_min_5kva`, "
        "`bay_depth_min_mm`. Côté application, `CatalogStore` calcule en plus `price_eur` et "
        "`eur_per_kwh` à partir de la meilleure offre chiffrée.")
    add("- **Politique prix :** une offre `HT` chiffrée est préférée ; à défaut seulement, un "
        "prix `TTC` public est affiché et signalé comme tel. Sans prix, l'interface affiche "
        "« Prix pro sur devis ».")
    add("")
    add("## 5. Limites")
    add("")
    add("- Aucune batterie n'a été testée physiquement ; les capacités et DOD sont celles des "
        "fiches constructeur fournies.")
    add("- Les prix entreprise ne sont pas publics chez la plupart des distributeurs pro "
        "(Rexel inclus) : ils restent à confirmer sur devis.")
    add("- Les prix n'incluent ni transport ADR (200 à 1 000 € selon la masse), ni câblage, "
        "ni coffret, ni pose.")
    add("- La compatibilité Victron indiquée reprend les règles de la base technique ; elle ne "
        "remplace pas la validation du profil CAN et du paramétrage DVCC.")
    add("- Les capacités de la PC300 varient selon la configuration (280–314 Ah) : les valeurs "
        "retenues sont la borne basse, par prudence.")
    add("- **Écarts terrain signalés au §1.3** : le Gobel « PC200 » est vendu 280 Ah / 15 kWh "
        "(PC200 = BMS 200 A) et le PC300 est devenu PC314 ; la Felicity trouvée est la variante "
        "-OL (IP65), pas la -RM rack. Ces écarts sont documentés, pas corrigés en silence.")
    add("- **Rexel** : aucune des 20 références n'est disponible en marque propre Rexel au "
        "08/12/2026 ; les équivalents MadEnR / APstorage du §3.2 restent à qualifier "
        "techniquement (protocole, compatibilité onduleur).")
    add("- **Sources non vérifiées** : plusieurs distributeurs pro (123batterie.fr, Oscaro "
        "Power, NKON, Levac Solar, Blue Solar, Reestart Solar) étaient inaccessibles depuis "
        "l'environnement de recherche. Leur absence du comparatif ne signifie pas absence de "
        "l'offre sur le marché.")
    add("- Les prix mélangent volontairement deux natures : prix **HT entreprise** quand ils "
        "sont affichés, prix **TTC public** sinon. Ils ne sont pas comparables directement et "
        "ne constituent pas un devis.")
    add("")
    return "\n".join(lines)


# ── Rendu CSV ────────────────────────────────────────────────────────────────
CSV_COLUMNS = [
    "id", "brand", "model", "name", "family", "form", "topology", "voltage_nominal_v",
    "capacity_ah", "energy_kwh", "dod_pct", "energy_usable_kwh", "charge_current_max_a",
    "discharge_current_max_a", "peak_current_a", "peak_duration_s", "width_mm", "depth_mm",
    "height_mm", "rack_u", "mass_kg", "bus_protocols", "victron_compat", "victron_cable",
    "max_parallel", "bay_depth_min_mm", "modules_min_5kva", "sourcing_statut", "nb_offres",
    "meilleur_prix_eur", "meilleur_type_prix", "fournisseur_principal", "url_principale",
    "notes",
]


def render_csv(cat: dict) -> str:
    buf = io.StringIO()
    writer = csv.writer(buf, delimiter=";", lineterminator="\n")
    writer.writerow(CSV_COLUMNS)
    for i in cat["items"]:
        offer = best_offer(i)
        offers = (i.get("sourcing") or {}).get("offres") or []
        row = {
            "id": i["id"],
            "brand": i["brand"],
            "model": i["model"],
            "name": i["name"],
            "family": i["family"],
            "form": i["form"],
            "topology": i["topology"],
            "voltage_nominal_v": i["voltage_nominal_v"],
            "capacity_ah": i["capacity_ah"],
            "energy_kwh": i["energy_kwh"],
            "dod_pct": i["dod_pct"],
            "energy_usable_kwh": i["energy_usable_kwh"],
            "charge_current_max_a": i["charge_current_max_a"],
            "discharge_current_max_a": i["discharge_current_max_a"],
            "peak_current_a": i["peak_current_a"],
            "peak_duration_s": i["peak_duration_s"],
            "width_mm": i["width_mm"],
            "depth_mm": i["depth_mm"],
            "height_mm": i["height_mm"],
            "rack_u": i["rack_u"] if i["rack_u"] is not None else "",
            "mass_kg": i["mass_kg"],
            "bus_protocols": " / ".join(i["bus_protocols"]),
            "victron_compat": i["victron_compat"],
            "victron_cable": i.get("victron_cable") or "",
            "max_parallel": i["max_parallel"],
            "bay_depth_min_mm": i["bay_depth_min_mm"],
            "modules_min_5kva": i["modules_min_5kva"],
            "sourcing_statut": (i.get("sourcing") or {}).get("status", ""),
            "nb_offres": len(offers),
            "meilleur_prix_eur": offer["prix_eur"] if offer else "",
            "meilleur_type_prix": offer["type_prix"] if offer else "",
            "fournisseur_principal": (offer or {}).get("fournisseur", ""),
            "url_principale": (offer or {}).get("url", ""),
            "notes": " | ".join(i["notes"]),
        }
        writer.writerow([row[c] for c in CSV_COLUMNS])
    return "\ufeff" + buf.getvalue()  # BOM UTF-8, comme le CSV EVShop


# ── main ─────────────────────────────────────────────────────────────────────
def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--check", action="store_true",
                    help="ne rien écrire : valide et vérifie que CSV/MD sont à jour")
    ap.add_argument("--strict", action="store_true",
                    help="échouer aussi si un modèle n'a aucune offre chiffrée")
    args = ap.parse_args()

    if not CATALOG.is_file():
        print(f"ERREUR : {CATALOG} introuvable", file=sys.stderr)
        return 1
    try:
        cat = json.loads(CATALOG.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        print(f"ERREUR : JSON invalide ({exc})", file=sys.stderr)
        return 1

    errors, warnings = validate(cat)
    for warning in warnings:
        print(f"avertissement : {warning}", file=sys.stderr)
    for error in errors:
        print(f"ERREUR : {error}", file=sys.stderr)
    if errors:
        return 1
    if warnings and args.strict:
        print("ERREUR : --strict et des avertissements subsistent", file=sys.stderr)
        return 1

    md = render_md(cat)
    csv_text = render_csv(cat)
    outputs = {MD_OUT: md, CSV_OUT: csv_text}

    if args.check:
        stale = []
        for path, content in outputs.items():
            if not path.is_file():
                stale.append(f"{path.relative_to(ROOT)} manquant")
            elif path.read_text(encoding="utf-8") != content:
                stale.append(f"{path.relative_to(ROOT)} désynchronisé")
        for message in stale:
            print(f"ERREUR : {message} (relancer sans --check)", file=sys.stderr)
        if stale:
            return 1
        print(f"OK : catalogue valide, {len(cat['items'])} références, sorties à jour.")
        return 0

    MD_OUT.parent.mkdir(parents=True, exist_ok=True)
    for path, content in outputs.items():
        path.write_text(content, encoding="utf-8")
        print(f"écrit : {path.relative_to(ROOT)}")
    print(f"OK : {len(cat['items'])} références validées, "
          f"{len([i for i in cat['items'] if (i.get('sourcing') or {}).get('offres')])} "
          f"avec au moins une offre d'achat.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
