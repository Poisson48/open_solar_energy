#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Génère le fichier de données LaTeX du rapport final d'étude photovoltaïque.

Source : un projet Open Solar Energy au format JSON, soit
  * un export « Export JSON » de l'application (un seul projet), soit
  * la base de projets de l'application (liste), p. ex.
    ~/.local/share/OpenSolarEnergy/OpenSolarEnergy/projects_backup.json

Usage :
    python3 scripts/generate_report_tex.py --list
    python3 scripts/generate_report_tex.py --project "Voisine"
    python3 scripts/generate_report_tex.py --json mon_projet.json --out docs/rapport-final/donnees.tex
    python3 scripts/generate_report_tex.py --project Voisine --build

Le script écrit docs/rapport-final/donnees.tex (surchargeable) puis, avec
--build, compile le PDF via docs/latex/build.sh.
"""

import argparse
import datetime as _dt
import json
import os
import re
import subprocess
import sys
import unicodedata

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_OUT = os.path.join(REPO, "docs", "rapport-final", "donnees.tex")
STORE = os.path.expanduser(
    "~/.local/share/OpenSolarEnergy/OpenSolarEnergy/projects_backup.json"
)

MONTHS = ["Jan", "Fév", "Mar", "Avr", "Mai", "Juin",
          "Juil", "Aoû", "Sep", "Oct", "Nov", "Déc"]

# ---------------------------------------------------------------------------
# utilitaires
# ---------------------------------------------------------------------------

def esc(value):
    """Échappe une chaîne pour LaTeX (texte brut, encodage UTF-8 + T1)."""
    if value is None:
        return ""
    s = str(value)
    table = [
        ("\\", r"\textbackslash{}"),
        ("&", r"\&"),
        ("%", r"\%"),
        ("$", r"\$"),
        ("#", r"\#"),
        ("_", r"\_"),
        ("{", r"\{"),
        ("}", r"\}"),
        ("~", r"\textasciitilde{}"),
        ("^", r"\textasciicircum{}"),
        ("×", r"\texttimes{}"),
        ("µ", r"\textmu{}"),
        ("²", r"\textsuperscript{2}"),
        ("€", r"\texteuro{}"),
        ("±", r"$\pm$"),
        ("≈", r"$\approx$"),
        ("≤", r"$\leq$"),
        ("≥", r"$\geq$"),
        ("→", r"$\rightarrow$"),
        ("•", r"\textbullet{}"),
        ("…", r"\ldots{}"),
        ("−", r"$-$"),
        ("–", r"--"),
    ]
    for a, b in table:
        s = s.replace(a, b)
    return s


def n(value, dec=0):
    """Nombre au format français LaTeX : 4\\,400 ou 52,1."""
    try:
        x = float(value)
    except (TypeError, ValueError):
        return "--"
    if not dec:
        x = round(x)
        return ("{:,.0f}".format(x)).replace(",", r"\,")
    s = "{:,.{d}f}".format(x, d=dec)
    integer, frac = s.rsplit(".", 1)
    return integer.replace(",", r"\,") + "," + frac


def money(value, dec=2):
    return n(value, dec) + r"~\texteuro{}"


def pct(value, dec=1):
    return n(value, dec) + r"~\%"


def unit(value, dec, suffix):
    return n(value, dec) + r"~" + suffix


def coord(value, dec=1):
    """Nombre brut à point décimal, pour les coordonnées pgfplots."""
    try:
        x = float(value)
    except (TypeError, ValueError):
        return "0"
    return ("{:." + str(dec) + "f}").format(x)


def as_float(value, default=0.0):
    try:
        return float(value)
    except (TypeError, ValueError):
        return default


def as_map(value):
    return value if isinstance(value, dict) else {}


def as_list(value):
    return value if isinstance(value, list) else []


def month_table_rows(rows, template):
    out = []
    for i, row in enumerate(rows):
        out.append(template(i, row))
    return " \\\\\n".join(out) + r" \\"


def norm(text):
    text = unicodedata.normalize("NFKD", str(text or ""))
    text = "".join(c for c in text if not unicodedata.combining(c))
    return text.lower().strip()


def reference(project, date):
    raw = norm(project.get("name") or "projet")
    letters = re.sub(r"[^a-z]", "", raw)[:3].upper() or "PRJ"
    return "ETU-{}-{}".format(date.strftime("%Y%m%d"), letters)


def french_date(date):
    return "{} {} {}".format(date.day, MONTHS_FULL[date.month - 1], date.year)


MONTHS_FULL = ["janvier", "février", "mars", "avril", "mai", "juin", "juillet",
               "août", "septembre", "octobre", "novembre", "décembre"]


def azimuth_label(az):
    """Libellé de l'orientation (0 = Sud, négatif = Est, positif = Ouest)."""
    sectors = [
        (0, "Sud"), (22.5, "Sud-Sud-Ouest"), (45, "Sud-Ouest"),
        (67.5, "Ouest-Sud-Ouest"), (90, "Ouest"), (112.5, "Ouest-Nord-Ouest"),
        (135, "Nord-Ouest"), (157.5, "Nord-Nord-Ouest"), (180, "Nord"),
        (-157.5, "Nord-Nord-Est"), (-135, "Nord-Est"), (-112.5, "Est-Nord-Est"),
        (-90, "Est"), (-67.5, "Est-Sud-Est"), (-45, "Sud-Est"),
        (-22.5, "Sud-Sud-Est"),
    ]
    a = float(az)
    best = min(sectors, key=lambda s: abs(((a - s[0] + 180) % 360) - 180))
    return best[1]


def install_label(kind):
    return {
        "offgrid": "Installation autonome hors réseau",
        "hybrid": "Installation hybride (réseau + stockage)",
        "grid": "Installation raccordée au réseau",
    }.get((kind or "grid").lower(), "Installation raccordée au réseau")


def detect_staleness(project, form, best, quote, system_cost):
    """Repère une incohérence entre le devis et les résultats de calcul."""
    problems = []
    if not best:
        problems.append("aucun résultat de dimensionnement enregistré")
        return problems

    ppeak = as_float(best.get("Ppeak"))
    panel_wp = as_float(form.get("panelWp"), 400)
    expected = round(ppeak * 1000.0 / panel_wp) if panel_wp else 0
    for line in quote:
        label = str(as_map(line).get("label", ""))
        m = re.search(r"(\d+)\s*[x×]\s*(\d+)\s*Wc", label)
        if m and expected:
            qty = int(m.group(1))
            if abs(qty - expected) > 1:
                problems.append(
                    "le devis mentionne {} modules alors que le calcul en retient {}"
                    .format(qty, expected))
            break
    total = sum(as_float(as_map(l).get("amount")) for l in quote
                if not as_map(l).get("note"))
    if total > 0 and system_cost > 0 and abs(total - system_cost) / system_cost > 0.02:
        problems.append(
            "le total du devis ({:.0f} €) diffère du coût du système calculé ({:.0f} €)"
            .format(total, system_cost))
    return problems


# ---------------------------------------------------------------------------
# extraction des données
# ---------------------------------------------------------------------------

class ReportData:
    def __init__(self, project, date):
        self.p = project
        self.date = date
        self.form = as_map(project.get("formState"))
        self.loc = as_map(project.get("location"))
        self.weather = as_list(project.get("weatherData"))
        self.weather_meta = as_map(project.get("weatherMeta"))
        self.terrain = as_map(project.get("terrain"))
        self.site = as_map(project.get("siteSurvey"))
        sizing = as_map(project.get("sizingResult"))
        self.best = as_map(sizing.get("best"))
        self.sizing = sizing
        bal = as_map(project.get("pvsystBalances"))
        self.kpi = as_map(bal.get("kpi"))
        self.balances = as_list(bal.get("balancesMonthly"))
        self.loss = as_list(bal.get("lossDiagram"))
        self.loss_tree = as_map(bal.get("lossTree"))
        self.pvgis = as_map(project.get("pvgisPvcalc"))
        self.bill = as_map(project.get("bill"))
        self.quote = as_list(project.get("quoteLines"))
        self.qmeta = as_map(project.get("quoteMeta"))
        self.layout = as_map(project.get("layout"))
        self.hourly = as_map(project.get("hourlyResult"))
        self.grid = as_map(project.get("gridResult"))
        self.client = as_map(project.get("client"))
        self.install = (project.get("installType")
                        or project.get("installationType") or "grid")
        self.offgrid = as_map(project.get("offgridResult"))
        self.calc = as_map(project.get("calcResults"))

        # --- valeurs de référence -------------------------------------
        self.ppeak = as_float(self.best.get("Ppeak"), as_float(self.form.get("Ppeak")))
        self.panel_wp = as_float(self.form.get("panelWp"), 400)
        self.panel_model = str(self.form.get("panelModel") or "Modules photovoltaïques")
        self.panel_area = as_float(self.form.get("panelArea"), 2.0)
        self.inverter = str(self.form.get("inverterModel") or "Onduleur")
        self.batt = as_float(self.form.get("battKwh"),
                             as_float(self.best.get("battKwh")))
        self.tilt = as_float(self.form.get("tilt"),
                             as_float(self.terrain.get("tilt"), 30))
        self.azimuth = as_float(self.form.get("azimuth"),
                                as_float(self.terrain.get("azimuth"), 0))
        self.n_panels = round(self.ppeak * 1000.0 / self.panel_wp) if self.panel_wp else 0

        self.e_grid = as_float(self.kpi.get("E_Grid_y"),
                               as_float(self.best.get("E_annual"),
                                        as_float(self.grid.get("E_annual"))))
        self.specific = as_float(
            self.kpi.get("specificYield"),
            (self.e_grid / self.ppeak) if self.ppeak else 0)
        self.pr = as_float(self.kpi.get("PR_pct"),
                           as_float(self.best.get("PR")) * 100.0)
        self.glob_inc = as_float(self.kpi.get("GlobInc_y"))
        self.glob_eff = as_float(self.kpi.get("GlobEff_y"))
        self.glob_hor = as_float(self.kpi.get("GlobHor_y"),
                                 sum(as_float(w.get("GHI")) for w in self.weather))
        self.t_amb = as_float(self.kpi.get("T_Amb_avg"))
        self.yr = as_float(self.kpi.get("Yr_d"))
        self.ya = as_float(self.kpi.get("Ya_d"))
        self.yf = as_float(self.kpi.get("Yf_d"))
        self.shade_pct = as_float(self.site.get("annualLossPct"))

        self.system_cost = as_float(
            self.best.get("systemCost"),
            as_float(self.form.get("systemCost"))
            or sum(as_float(as_map(l).get("amount")) for l in self.quote))
        self.incentive = as_float(self.best.get("incentive"))
        self.savings = as_float(self.best.get("savings"))
        self.payback = as_float(self.best.get("payback"))
        self.npv = as_float(self.best.get("npv"))
        self.lcoe = as_float(self.best.get("LCOE"))
        self.autoconso = as_float(self.best.get("autoconso"))
        self.injected = as_float(self.best.get("injected"))
        self.autoconso_rate = as_float(self.best.get("autoconsoRate"))
        self.coverage = as_float(self.best.get("coverage"))
        self.price_kwh = as_float(self.bill.get("priceBase"), 0.2516)
        bill_monthly = as_list(self.bill.get("monthlyKwh"))
        bill_ref = as_float(self.bill.get("subscriptionPerYear")) + sum(
            as_float(x) for x in bill_monthly) * self.price_kwh
        self.annual_bill = as_float(self.sizing.get("annualBill"), bill_ref)
        self.annual_load = as_float(
            self.sizing.get("annualLoad"),
            as_float(self.form.get("annualKwh"))
            or sum(as_float(x) for x in as_list(self.bill.get("monthlyKwh"))))
        self.injection_price = as_float(self.form.get("injectionPrice"))
        self.tva = as_float(self.qmeta.get("tva"), 0.10)
        self.remise = as_float(self.qmeta.get("remise"))
        self.installer = as_map(self.qmeta.get("installer"))

        # --- projets hors réseau (autonomes) -------------------------
        self.is_offgrid = str(self.install or "").lower() == "offgrid"
        self.offgrid = {}
        if self.is_offgrid:
            hy = as_map(project.get("hourlyYear"))
            econ = as_map(as_map(as_map(project.get("calcResults"))
                                 .get("offgrid")).get("economic"))
            days = [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31]
            monthly = as_list(econ.get("monthly"))
            pv_year = as_float(hy.get("pvYear"))
            if not pv_year:
                pv_year = sum(as_float(as_map(m).get("e_prod_day")) * days[i]
                              for i, m in enumerate(monthly[:12]))
            load_year = as_float(hy.get("loadYear"),
                                 as_float(econ.get("annual_conso")))
            self.offgrid = {
                "pv_year": pv_year,
                "load_year": load_year,
                "autoconso": as_float(hy.get("autoconsoYear")),
                "surplus": as_float(hy.get("surplusYear")),
                "rate": as_float(hy.get("autoconsoRate")),
                "coverage": as_float(econ.get("coverageRate")),
                "autonomy": as_float(econ.get("autonomyDays")),
                "deficit": as_float(econ.get("deficit_days")),
                "cost_pv": as_float(econ.get("costPV")),
                "cost_batt": as_float(econ.get("costBatt")),
                "batt_life": as_float(econ.get("battLifeYears")),
                "batt_usable": as_float(econ.get("C_usable")),
                "batt_gross": as_float(econ.get("C_batt_gross")),
                "monthly": monthly,
            }
            if pv_year:
                self.e_grid = pv_year
            if self.ppeak:
                self.specific = self.e_grid / self.ppeak
            if self.offgrid["autoconso"]:
                self.autoconso = self.offgrid["autoconso"]
            if self.offgrid["surplus"]:
                self.injected = self.offgrid["surplus"]
            if self.offgrid["rate"]:
                self.autoconso_rate = self.offgrid["rate"]
            if load_year:
                self.annual_load = load_year
            if self.offgrid["coverage"]:
                self.coverage = self.offgrid["coverage"]
            h_i = as_float(self.pvgis.get("H_i_y"))
            if h_i and self.ppeak:
                self.pr = self.e_grid * 100.0 / (h_i * self.ppeak)
            self.annual_bill = 0.0

        self.client_name = (str(self.client.get("name") or self.client.get("nom")
                                or "").strip())
        self.client_address = (str(self.client.get("address")
                                   or self.client.get("adresse") or "").strip())
        self.client_email = str(self.client.get("email") or "").strip()
        self.client_phone = (str(self.client.get("phone") or self.client.get("tel")
                                 or "").strip())
        self.site_name = str(self.loc.get("name") or "").strip()
        self.lat = self.loc.get("lat")
        self.lon = self.loc.get("lon")
        self.alt = self.loc.get("alt")
        self.ref = reference(project, date)

        self.problems = detect_staleness(project, self.form, self.best,
                                         self.quote, self.system_cost)
        if self.is_offgrid and self.offgrid:
            self.problems = []

    # -- helpers -----------------------------------------------------------
    def co2_kg(self):
        factor = 0.052  # kg CO2eq / kWh (ordre de grandeur mix France)
        if as_float(self.grid.get("CO2")):
            return as_float(self.grid.get("CO2"))
        return self.e_grid * factor

    # Modèle économique identique à l'application (src/core/finance.cpp) :
    # actualisation 4 %/an, hausse de l'électricité 3 %/an, dégradation 0,5 %/an,
    # O&M 0,5 %/an du coût système, remplacement onduleur 12 % en année 15.
    DISCOUNT = 0.04
    ESCALATION = 0.03
    DEGRADATION = 0.005
    OM_RATE = 0.005
    INVERTER_YEAR = 15
    INVERTER_RATE = 0.12

    def _net_gain(self, year, first_year_gain):
        gain = (first_year_gain * (1 + self.ESCALATION) ** (year - 1)
                * (1 - self.DEGRADATION) ** (year - 1))
        gain -= self.OM_RATE * self.system_cost
        if year == self.INVERTER_YEAR:
            gain -= self.INVERTER_RATE * self.system_cost
        return gain

    def discounted_payback(self, first_year_gain):
        if first_year_gain <= 0 or self.system_cost <= 0:
            return None
        cum = 0.0
        for y in range(1, 41):
            cum += self._net_gain(y, first_year_gain) / (1 + self.DISCOUNT) ** y
            if cum >= self.system_cost:
                return y
        return None

    def cashflow(self, years=25):
        """Trésorerie cumulée actualisée (identique au calcul de payback de l'app)."""
        rows = [(0, -self.system_cost)]
        cum = -self.system_cost
        for y in range(1, years + 1):
            cum += self._net_gain(y, self.savings) / (1 + self.DISCOUNT) ** y
            rows.append((y, cum))
        return rows

    def scenarios(self):
        base = self.savings
        cases = [
            ("Production −10 %", 0.90 * base),
            ("Production −5 %", 0.95 * base),
            ("Référence", base),
            ("Prix de l'énergie +20 %", 1.12 * base),
            ("Prix de l'énergie +40 %", 1.24 * base),
        ]
        return [(label, gain, self.discounted_payback(gain))
                for label, gain in cases]


# ---------------------------------------------------------------------------
# génération du fichier LaTeX
# ---------------------------------------------------------------------------

def define(name, value):
    return "\\newcommand{\\%s}{%s}\n" % (name, value)


def generate(data, anonymize=False):
    out = []
    add = out.append
    add("% =====================================================================\n")
    add("% donnees.tex — données du rapport final d'étude photovoltaïque\n")
    add("% GÉNÉRÉ AUTOMATIQUEMENT par scripts/generate_report_tex.py\n")
    add("%% Source : projet « %s » (id %s)\n" %
        (esc(data.p.get("name")), esc(data.p.get("id"))))
    add("%% Généré le %s — ne pas éditer à la main.\n" %
        _dt.datetime.now().strftime("%d/%m/%Y %H:%M"))
    add("% =====================================================================\n")

    client = data.client_name or "Client"
    site = data.site_name or "Site à préciser"
    if anonymize:
        client = "M. et Mme Exemple"
        site = "Habitation — Sud de la France"

    # --- identification ---------------------------------------------------
    add(define("Dref", esc(data.ref)))
    add(define("Ddate", esc(french_date(data.date))))
    add(define("DdateCourt", data.date.strftime("%d/%m/%Y")))
    add(define("Dversion", "1.0"))
    add(define("Dclient", esc(client)))
    add(define("DclientEmail", esc("" if anonymize else data.client_email)))
    add(define("DclientPhone", esc("" if anonymize else data.client_phone)))
    add(define("DclientAddress", esc(data.client_address)))
    add(define("Dsite", esc(site)))
    if anonymize:
        add(define("Dlat", ""))
        add(define("Dlon", ""))
        add(define("Dalt", n(data.alt) if data.alt else ""))
    else:
        add(define("Dlat", n(data.lat, 4) if data.lat is not None else ""))
        add(define("Dlon", n(data.lon, 4) if data.lon is not None else ""))
        add(define("Dalt", n(data.alt) if data.alt else ""))
    add(define("Dinstall", esc(install_label(data.install))))
    add(define("Dvariant", "Simulation principale"))
    vendor = str(data.installer.get("name") or "").strip() or "[À COMPLÉTER]"
    add(define("Dvendor", esc(vendor)))
    add(define("DvendorSiret",
               esc(str(data.installer.get("siret") or "").strip() or "[À COMPLÉTER]")))
    add(define("DvendorRge",
               esc(str(data.installer.get("rge") or "").strip() or "[À COMPLÉTER]")))
    add(define("DsourceMetier",
               esc("Données météo : %s" % (data.weather_meta.get("source")
                                           or "Open-Meteo / PVGIS"))))

    # --- système ----------------------------------------------------------
    add(define("Dppeak", n(data.ppeak, 2)))
    add(define("DnPanels", str(data.n_panels)))
    add(define("DpanelWp", n(data.panel_wp)))
    add(define("DpanelModel", esc(data.panel_model)))
    add(define("DpanelArea", n(data.panel_area, 2)))
    add(define("DarrayArea", n(data.panel_area * data.n_panels, 1)))
    add(define("Dinverter", esc(data.inverter)))
    inverter_pac = as_float(data.form.get("inverterPac"))
    add(define("DinverterPac", n(inverter_pac, 2) if inverter_pac else "--"))
    add(define("DratioDCAC",
               n(data.ppeak / inverter_pac, 2) if inverter_pac else "--"))
    inv_type = str(data.form.get("inverterType") or "").strip()
    add(define("DinverterType", esc(inv_type)))
    add(define("Dtilt", n(data.tilt, 1)))
    add(define("Dazimuth", n(data.azimuth, 1)))
    add(define("Dorientation", esc(azimuth_label(data.azimuth))))
    add(define("DshadePct", pct(data.shade_pct)))
    if data.batt > 0:
        add(define("Dbattery", "Stockage batterie %s~kWh" % n(data.batt, 1)))
        add(define("DflagBattery", "1"))
    else:
        add(define("Dbattery", "Sans stockage"))
        add(define("DflagBattery", "0"))
    add(define("DflagOffgrid", "1" if str(data.install).lower() == "offgrid" else "0"))

    # zones d'implantation
    roofs = as_list(data.layout.get("roofs"))
    rows = []
    for r in roofs:
        r = as_map(r)
        positions = as_list(r.get("positions"))
        rtilt = as_float(as_map(positions[0]).get("tilt")) if positions else data.tilt
        rows.append("%s & %s & %s & %s" % (
            esc(r.get("name") or "Zone"),
            n(as_float(r.get("nPanels"))),
            n(rtilt, 1) + r"\textdegree{}",
            n(as_float(r.get("azimuth")), 0) + r"\textdegree{}"))
    if rows:
        add(define("DlayoutRows", " \\\\\n".join(rows) + r" \\"))
        add(define("DflagLayout", "1"))
    else:
        add(define("DlayoutRows", ""))
        add(define("DflagLayout", "0"))

    # --- météo ------------------------------------------------------------
    add(define("DghiAnnual", n(data.glob_hor)))
    add(define("DtambAvg", n(data.t_amb, 1)))
    wrows = []
    wcoords_ghi, wcoords_dhi, wcoords_temp = [], [], []
    for i, w in enumerate(data.weather[:12]):
        w = as_map(w)
        ghi = as_float(w.get("GHI"))
        dhi = as_float(w.get("DHI"))
        temp = as_float(w.get("T_avg"))
        wrows.append("%s & %s & %s & %s" % (
            MONTHS[i], n(ghi, 1), n(dhi, 1), n(temp, 1)))
        wcoords_ghi.append("(%d,%s)" % (i + 1, coord(ghi, 1)))
        wcoords_dhi.append("(%d,%s)" % (i + 1, coord(dhi, 1)))
        wcoords_temp.append("(%d,%s)" % (i + 1, coord(temp, 1)))
    if wrows:
        add(define("DweatherRows", " \\\\\n".join(wrows) + r" \\"))
        add(define("DweatherGhi", " ".join(wcoords_ghi)))
        add(define("DweatherDhi", " ".join(wcoords_dhi)))
        add(define("DweatherTemp", " ".join(wcoords_temp)))
        add(define("DflagWeather", "1"))
    else:
        add(define("DflagWeather", "0"))

    # --- production -------------------------------------------------------
    add(define("DEgrid", n(data.e_grid)))
    add(define("Dspecific", n(data.specific)))
    add(define("Dpr", n(data.pr, 1)))
    add(define("DglobInc", n(data.glob_inc)))
    add(define("DglobEff", n(data.glob_eff)))
    add(define("Dyr", n(data.yr, 2)))
    add(define("Dya", n(data.ya, 2)))
    add(define("Dyf", n(data.yf, 2)))

    prows, pcoords, gcoords = [], [], []
    if data.balances:
        for i, b in enumerate(data.balances[:12]):
            b = as_map(b)
            prows.append("%s & %s & %s & %s & %s & %s & %s & %s & %s" % (
                MONTHS[i],
                n(as_float(b.get("GlobHor")), 1),
                n(as_float(b.get("DiffHor")), 1),
                n(as_float(b.get("T_Amb")), 1),
                n(as_float(b.get("GlobInc")), 1),
                n(as_float(b.get("GlobEff")), 1),
                n(as_float(b.get("EArray"))),
                n(as_float(b.get("E_Grid"))),
                n(as_float(b.get("PR")), 3)))
            pcoords.append("(%d,%s)" % (i + 1, coord(as_float(b.get("E_Grid")), 0)))
            gcoords.append("(%d,%s)" % (i + 1, coord(as_float(b.get("GlobInc")), 1)))
        # ligne annuelle
        prows.append(r"\rowcolor{oseGreen!8}\textbf{Année} & \textbf{%s} & \textbf{%s} & \textbf{%s} & \textbf{%s} & \textbf{%s} & \textbf{%s} & \textbf{%s} & \textbf{--}" % (
            n(sum(as_float(as_map(b).get("GlobHor")) for b in data.balances)),
            n(sum(as_float(as_map(b).get("DiffHor")) for b in data.balances)),
            n(data.t_amb, 1),
            n(data.glob_inc),
            n(data.glob_eff),
            n(sum(as_float(as_map(b).get("EArray")) for b in data.balances)),
            n(data.e_grid)))
        add(define("DprodRows", " \\\\\n".join(prows) + r" \\"))
        add(define("DprodCoords", " ".join(pcoords)))
        add(define("DglobCoords", " ".join(gcoords)))
        add(define("DflagBalances", "1"))
    else:
        add(define("DflagBalances", "0"))

    # --- consommation -----------------------------------------------------
    monthly = as_list(data.bill.get("monthlyKwh"))
    ccoords = []
    crows = []
    if len(monthly) == 12 and any(as_float(x) for x in monthly):
        for i, v in enumerate(monthly):
            ccoords.append("(%d,%s)" % (i + 1, coord(as_float(v), 0)))
            crows.append("%s & %s" % (MONTHS[i], n(as_float(v))))
        add(define("DconsCoords", " ".join(ccoords)))
        add(define("DconsRows", " \\\\\n".join(crows) + r" \\"))
        add(define("DflagConsumption", "1"))
    else:
        add(define("DflagConsumption", "0"))
    add(define("DannualLoad", n(data.annual_load)))
    add(define("DannualBill", money(data.annual_bill, 0)))
    add(define("DpriceKwh", n(data.price_kwh, 4)))

    # --- bilan économique -------------------------------------------------
    add(define("DsystemCost", money(data.system_cost, 0)))
    add(define("Dincentive", money(data.incentive, 0) if data.incentive else "--"))
    add(define("DnetCost", money(max(0.0, data.system_cost - data.incentive), 0)))
    add(define("Dsavings", money(data.savings, 0) if data.savings else "--"))
    add(define("Dpayback",
               (n(data.payback, 0) + r"~ans") if data.payback > 0 else r"--"))
    add(define("Dnpv", money(data.npv, 0) if data.npv else "--"))
    add(define("Dlcoe", (n(data.lcoe, 3) + r"~\texteuro{}/kWh")
               if data.lcoe else "--"))
    add(define("Dautoconso", n(data.autoconso)))
    add(define("Dinjected", n(data.injected)))
    add(define("DautoconsoRate", pct(data.autoconso_rate)))
    add(define("Dcoverage", pct(data.coverage)))
    add(define("DcostPerKwc", money(data.system_cost / data.ppeak, 0)
               if data.ppeak else "--"))
    add(define("DinjectionPrice", n(data.injection_price, 4)))
    add(define("DflagSavings", "1" if data.savings > 0 else "0"))

    cash = data.cashflow()
    ccoords2 = " ".join("(%d,%s)" % (y, coord(v, 0)) for y, v in cash)
    add(define("DcashCoords", ccoords2))
    years_positive = next((y for y, v in cash if y > 0 and v >= 0), None)
    add(define("DcashPositive", (n(years_positive) + r"~ans")
               if years_positive else "--"))

    srows = []
    for label, gain, pb in data.scenarios():
        srows.append("%s & %s & %s" % (
            esc(label),
            money(gain, 0),
            (n(pb, 0) + r"~ans") if pb else "--"))
    add(define("DscenarioRows", " \\\\\n".join(srows) + r" \\"))

    # --- devis ------------------------------------------------------------
    qrows = []
    subtotal = 0.0
    for line in data.quote:
        line = as_map(line)
        if line.get("note") and as_float(line.get("amount")) <= 0:
            continue
        amount = as_float(line.get("amount"))
        subtotal += amount
        qty = as_float(line.get("qty"), 1) or 1
        qrows.append("%s & %s & %s & %s & %s" % (
            esc(line.get("label")),
            n(qty),
            esc(line.get("unit") or "ens."),
            money(amount / qty, 2),
            money(amount, 2)))
    if qrows:
        remise = subtotal * data.remise / 100.0
        base = subtotal - remise
        tva = base * data.tva
        ttc = base + tva
        add(define("DquoteRows", " \\\\\n".join(qrows) + r" \\"))
        add(define("Dsubtotal", money(subtotal)))
        add(define("Dremise", money(remise) if remise else "--"))
        add(define("DbaseHt", money(base)))
        add(define("DtvaAmount", money(tva)))
        add(define("DtvaPct", n(data.tva * 100, 0)))
        add(define("DtotalTtc", money(ttc)))
        add(define("DflagQuote", "1"))
    else:
        add(define("DflagQuote", "0"))
        add(define("DtvaPct", n(data.tva * 100, 0)))

    # --- environnement ----------------------------------------------------
    co2 = data.co2_kg()
    co2_25 = sum(co2 * (0.995 ** y) for y in range(25))
    add(define("DcoEmis", n(co2)))
    add(define("DcoEmisTotal", n(co2_25 / 1000.0, 1)))

    # --- hors réseau ------------------------------------------------------
    if data.offgrid:
        days = [31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31]
        rows, prod_c, cons_c = [], [], []
        for i, m in enumerate(data.offgrid["monthly"][:12]):
            m = as_map(m)
            prod = as_float(m.get("e_prod_day")) * days[i]
            conso = as_float(m.get("e_conso_day")) * days[i]
            surplus = as_float(m.get("surplus_kwh"))
            rows.append("%s & %s & %s & %s" % (
                MONTHS[i], n(prod, 0), n(conso, 0), n(surplus, 0)))
            prod_c.append("(%d,%s)" % (i + 1, coord(prod, 0)))
            cons_c.append("(%d,%s)" % (i + 1, coord(conso, 0)))
        if rows:
            add(define("DoffgridRows", " \\\\\n".join(rows) + r" \\"))
            add(define("DoffgridProdCoords", " ".join(prod_c)))
            add(define("DoffgridConsCoords", " ".join(cons_c)))
        add(define("DoffgridPvYear", n(data.offgrid["pv_year"])))
        add(define("DoffgridLoadYear", n(data.offgrid["load_year"])))
        add(define("DoffgridAutonomy",
                   (n(data.offgrid["autonomy"], 0) + r"~jours/an")
                   if data.offgrid["autonomy"] else "--"))
        add(define("DoffgridCoverage", pct(data.offgrid["coverage"])))
        deficit = data.offgrid["deficit"]
        add(define("DoffgridDeficit",
                   ((n(deficit, 0) if deficit > 1 else "1") +
                    (r"~jours/an" if deficit > 1 else r"~jour/an"))
                   if deficit else "--"))
        add(define("DoffgridCostPv", money(data.offgrid["cost_pv"], 0)
                   if data.offgrid["cost_pv"] else "--"))
        add(define("DoffgridCostBatt", money(data.offgrid["cost_batt"], 0)
                   if data.offgrid["cost_batt"] else "--"))
        add(define("DoffgridBattLife",
                   (n(data.offgrid["batt_life"], 0) + r"~ans")
                   if data.offgrid["batt_life"] else "--"))
        add(define("DoffgridBattUsable",
                   (n(data.offgrid["batt_usable"], 1) + r"~kWh")
                   if data.offgrid["batt_usable"] else "--"))
        add(define("DoffgridBattGross",
                   (n(data.offgrid["batt_gross"], 1) + r"~kWh")
                   if data.offgrid["batt_gross"] else "--"))
        add(define("DflagOffgridData", "1"))
    else:
        add(define("DflagOffgridData", "0"))

    # --- pertes -----------------------------------------------------------
    lrows = []
    lbar = []
    idx = 0
    for step in data.loss:
        step = as_map(step)
        label = step.get("label") or ""
        energy = as_float(step.get("energy"))
        delta = as_float(step.get("deltaPct"))
        unit_s = escape_unit(step.get("unit") or "")
        lrows.append("%s & %s & %s & %s" % (
            esc(LOSS_LABELS.get(step.get("id"), label)),
            n(energy, 1),
            unit_s,
            (n(delta, 1) + r"~\%") if step.get("isLoss") else "--"))
        if (step.get("isLoss") and abs(delta) >= 0.5
                and step.get("id") in ELECTRICAL_LOSSES):
            idx += 1
            lbar.append((idx, abs(delta),
                         esc(LOSS_LABELS.get(step.get("id"), label))))
    if lrows:
        add(define("DlossRows", " \\\\\n".join(lrows) + r" \\"))
        add(define("DflagLoss", "1"))
    else:
        add(define("DflagLoss", "0"))
    if lbar:
        add(define("DlossBarCoords",
                   " ".join("(%d,%s)" % (i, coord(v, 1)) for i, v, _ in lbar)))
        add(define("DlossBarTicks", ",".join(str(i) for i, _, _ in lbar)))
        add(define("DlossBarLegend",
                   "\n\n{\\sffamily\\footnotesize\\color{oseMuted}Légende : "
                   + " \\textperiodcentered{} ".join(
                       "%d.~%s" % (i, lab.replace("\\", ""))
                       for i, _, lab in lbar) + "}"))
        add(define("DflagLossChart", "1"))
    else:
        add(define("DflagLossChart", "0"))

    # --- PVGIS ------------------------------------------------------------
    if data.pvgis:
        add(define("DflagPvgis", "1"))
        add(define("DpvgisEy", n(as_float(data.pvgis.get("E_y")), 0)))
        add(define("DpvgisHiy", n(as_float(data.pvgis.get("H_i_y")), 0)))
        add(define("DpvgisSpec", n(as_float(data.pvgis.get("E_y"))
                                   / max(data.ppeak, 0.01), 0)
                   if data.ppeak else "--"))
        add(define("DpvgisSource", esc(str(data.pvgis.get("radiation_db") or "--"))))
        add(define("DpvgisYears", "%s–%s" % (data.pvgis.get("year_min") or "--",
                                            data.pvgis.get("year_max") or "--")))
        pv = as_list(data.pvgis.get("monthly"))
        prow = []
        for i, m in enumerate(pv[:12]):
            m = as_map(m)
            prow.append("%s & %s & %s & %s" % (
                MONTHS[i], n(as_float(m.get("E_m")), 0),
                n(as_float(m.get("H_i_m")), 1), n(as_float(m.get("SD_m")), 1)))
        add(define("DpvgisRows", " \\\\\n".join(prow) + r" \\") if prow
            else define("DpvgisRows", ""))
        if data.e_grid and as_float(data.pvgis.get("E_y")):
            dev = (data.e_grid - as_float(data.pvgis.get("E_y"))) \
                / as_float(data.pvgis.get("E_y")) * 100.0
            add(define("DpvgisDeviation",
                       ("+" if dev >= 0 else "") + n(dev, 0) + r"~\%"))
            add(define("DflagPvgisGap", "1" if abs(dev) > 25 else "0"))
        else:
            add(define("DpvgisDeviation", "--"))
            add(define("DflagPvgisGap", "0"))
    else:
        add(define("DflagPvgis", "0"))

    # --- cohérence --------------------------------------------------------
    if data.problems:
        add(define("DflagStale", "1"))
        add(define("DstaleMsg", esc(" ; ".join(data.problems).capitalize() + ".")))
    else:
        add(define("DflagStale", "0"))
        add(define("DstaleMsg", ""))

    return "".join(out)


ELECTRICAL_LOSSES = {"TempLoss", "ModQual", "LID", "Mismatch", "OhmDC",
                     "OhmAC", "Other", "Inv", "IrrLoss"}

LOSS_LABELS = {
    "GlobHor": "Irradiation globale horizontale",
    "GlobInc": "Irradiation dans le plan des capteurs",
    "Shade": "Ombrages proches et lointains",
    "Soiling": "Salissures (soiling)",
    "IAM": "Facteur IAM (incidence)",
    "EArrNom": "Énergie nominale du champ (STC)",
    "IrrLoss": "Pertes basse irradiance",
    "TempLoss": "Pertes par température",
    "ModQual": "Qualité des modules",
    "LID": "Pertes LID (dégradation initiale)",
    "Mismatch": "Mismatch modules / strings",
    "OhmDC": "Pertes ohmiques DC",
    "OhmAC": "Pertes ohmiques AC",
    "Other": "Autres pertes du champ",
    "EArrMPP": "Énergie virtuelle au MPP",
    "Inv": "Pertes onduleur (rendement)",
    "E_Grid": "Énergie utile injectée (E_Grid)",
}


def escape_unit(unit):
    if unit == "kWh/m²":
        return r"kWh/m\textsuperscript{2}"
    if unit == "kWh":
        return "kWh"
    return esc(unit)


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------

def load(path):
    with open(path, "r", encoding="utf-8") as fh:
        data = json.load(fh)
    return data if isinstance(data, list) else [data]


def pick(projects, key):
    key_n = norm(key)
    for p in projects:
        if str(p.get("id")) == key:
            return p
    for p in projects:
        if norm(p.get("name")) == key_n:
            return p
    matches = [p for p in projects if key_n in norm(p.get("name"))]
    if len(matches) == 1:
        return matches[0]
    if matches:
        print("Plusieurs projets correspondent :", file=sys.stderr)
        for p in matches:
            print("  - %s (%s)" % (p.get("name"), p.get("id")), file=sys.stderr)
        sys.exit(2)
    return None


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    src = ap.add_mutually_exclusive_group()
    src.add_argument("--project", "-p", help="nom ou id du projet dans la base de l'application")
    src.add_argument("--json", "-j", help="fichier JSON d'un projet exporté")
    src.add_argument("--store", help="base de projets JSON (défaut : %s)" % STORE)
    ap.add_argument("--list", action="store_true", help="lister les projets disponibles")
    ap.add_argument("--out", "-o", default=DEFAULT_OUT, help="fichier donnees.tex de sortie")
    ap.add_argument("--date", help="date du rapport (AAAA-MM-JJ, défaut : aujourd'hui)")
    ap.add_argument("--anonymize", action="store_true",
                    help="masquer le nom du client et le site (exemple publiable)")
    ap.add_argument("--build", action="store_true", help="compiler le PDF après génération")
    ap.add_argument("--pdf", help="chemin du PDF à produire avec --build")
    args = ap.parse_args(argv)

    if args.list:
        store = args.store or STORE
        for p in load(store):
            print("%-34s %-42s %s" % (p.get("id"),
                                      (p.get("name") or "")[:42],
                                      p.get("updatedAt") or ""))
        return 0

    if not args.project and not args.json:
        ap.error("indiquer --project, --json ou --list")

    if args.json:
        projects = load(args.json)
        project = projects[0]
    else:
        projects = load(args.store or STORE)
        project = pick(projects, args.project)
        if project is None:
            print("Projet introuvable : %s" % args.project, file=sys.stderr)
            sys.exit(2)

    if args.date:
        date = _dt.datetime.strptime(args.date, "%Y-%m-%d").date()
    else:
        date = _dt.date.today()

    data = ReportData(project, date)
    text = generate(data, anonymize=args.anonymize)

    out = os.path.abspath(args.out)
    os.makedirs(os.path.dirname(out), exist_ok=True)
    with open(out, "w", encoding="utf-8") as fh:
        fh.write(text)
    rel = os.path.relpath(out, REPO)
    print("→ données LaTeX : %s" % rel)
    if data.problems:
        print("⚠ Incohérence détectée : %s" % " ; ".join(data.problems),
              file=sys.stderr)

    if args.build:
        slug = re.sub(r"[^A-Za-z0-9]+", "-", norm(project.get("name") or "projet")).strip("-")
        slug = slug or "projet"
        pdf = args.pdf or os.path.join(REPO, "docs", "rapport-final", "build",
                                       "rapport-%s.pdf" % slug)
        os.makedirs(os.path.dirname(os.path.abspath(pdf)), exist_ok=True)
        # le template attend donnees.tex dans son dossier : on le place là,
        # on compile, puis on archive les données hors du dossier du template
        target = os.path.join(REPO, "docs", "rapport-final", "donnees.tex")
        with open(target, "w", encoding="utf-8") as fh:
            fh.write(text)
        cmd = [os.path.join(REPO, "docs", "latex", "build.sh"),
               os.path.join(REPO, "docs", "rapport-final", "rapport-final.tex"),
               os.path.abspath(pdf)]
        print("→ compilation :", " ".join(cmd))
        try:
            subprocess.run(cmd, check=True)
        finally:
            archive = os.path.join(REPO, "docs", "rapport-final", "build",
                                   "donnees-%s.tex" % slug)
            os.makedirs(os.path.dirname(archive), exist_ok=True)
            os.replace(target, archive)
            print("→ données archivées :", os.path.relpath(archive, REPO))
    return 0


if __name__ == "__main__":
    sys.exit(main())
