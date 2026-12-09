import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "controls"

OseTabPage {
    id: root
    title: "Hors réseau"
    subtitle: "Optimisation Ppeak × batterie pour autonomie."
    nextTabId: AppController.nextPrimaryTab()
    nextTabLabel: AppController.tabLabel(AppController.nextPrimaryTab())

    property bool calculatingOffgrid: false
    property int offgridRequest: -1
    property string offgridInputs: ""

    function offgridInputSignature() {
        return JSON.stringify([dayField.text, nightField.text, dodField.text, covField.text,
                               deficitMax.text, modeBox.currentValue, battTech.currentText,
                               offgridBatteryBox.currentValue])
    }

    Connections {
        target: AppController
        function onOffgridCalculationReady(requestId, ok, error, result) {
            if (requestId !== root.offgridRequest) return
            root.offgridRequest = -1
            if (!ok) {
                AppController.toast("Calcul hors réseau : " + error, 5000)
            } else if (root.offgridInputSignature() !== root.offgridInputs) {
                AppController.toast("Calcul non appliqué : les paramètres ont changé", 4500)
            } else if (!AppController.commitOffgridCalculation(requestId)) {
                AppController.toast("Calcul non appliqué : le projet a changé", 4500)
            } else {
                root.lastResult = result
                root.recommendedBest = result.best || {}
            }
            root.calculatingOffgrid = false
        }
    }

    property bool importingEnedis: false
    property int enedisRequest: -1
    property string enedisProjectId: ""
    property string enedisInputs: ""

    function enedisInputSignature() {
        return JSON.stringify([Projects.currentProject.monthlyKwh, Projects.currentProject.formState,
                               dayField.text, nightField.text])
    }

    Connections {
        target: Enedis
        function onFileParsed(requestId, r) {
            if (requestId !== root.enedisRequest) return
            root.enedisRequest = -1
            if (Projects.currentId !== root.enedisProjectId) {
                root.importingEnedis = false
                return
            }
            if (root.enedisInputSignature() !== root.enedisInputs) {
                AppController.toast("Import Enedis non appliqué : les données ont changé pendant la lecture", 4500)
                root.importingEnedis = false
                return
            }
            if (!r.ok) {
                AppController.toast(r.error || "Import Enedis échoué", 3500)
                root.importingEnedis = false
                return
            }
            if (r.timedRows > 0 && !r.completeYear) {
                AppController.toast("Import non appliqué : la série horodatée ne couvre pas une année civile complète et régulière", 6000)
                root.importingEnedis = false
                return
            }
            let dayK = r.loadDayKwh
            let nightK = r.loadNightKwh
            if (dayK === undefined && nightK === undefined) {
                const kwh = (r.annualKwh || 0) / 365.0
                dayK = Math.round(kwh * 0.55 * 10) / 10
                nightK = Math.round(kwh * 0.45 * 10) / 10
            }
            dayField.text = String(dayK || 0)
            nightField.text = String(nightK || 0)
            Projects.updateCurrent({
                monthlyKwh: r.monthlyKwh, enedisImport: r,
                formState: Object.assign({}, Projects.currentProject.formState || {}, {
                    loadDayKwh: dayK || 0, loadNightKwh: nightK || 0,
                    dailyWh: Math.round(((dayK || 0) + (nightK || 0)) * 1000)
                })
            })
            AppController.toast(r.halfHourly
                ? ("Enedis 30 min : " + (dayK || 0) + " / " + (nightK || 0) + " kWh/j")
                : ("Enedis : " + (dayK || 0) + " / " + (nightK || 0) + " kWh/j"))
            root.importingEnedis = false
        }
    }

    property var lastResult: Projects.currentProject.offgridResult || ({})
    property var recommendedBest: (Projects.currentProject.offgridResult || {}).best || ({})
    property string loadedProjectId: ""

    Connections {
        target: Projects
        function onCurrentChanged() {
            if (root.loadedProjectId !== Projects.currentId)
                root.syncFromProject()
        }
    }

    readonly property real dayNightTotal: (Number(dayField.text) || 0) + (Number(nightField.text) || 0)

    function applyBattTech() {
        const t = battTech.currentText
        if (t.indexOf("LiFePO4") >= 0) dodField.text = "90"
        else if (t.indexOf("NMC") >= 0) dodField.text = "80"
        else dodField.text = "50"
    }

    function selectedBattery() {
        const f = Projects.currentProject.formState || {}
        // L'ID du projet fait foi : le ComboBox peut être resté sur une
        // sélection précédente après application depuis le catalogue.
        return Catalog.getBattery(f.batteryId || offgridBatteryBox.currentValue) || {}
    }

    function applyOffgridBattery() {
        const b = Catalog.getBattery(offgridBatteryBox.currentValue) || {}
        const f = Projects.currentProject.formState || {}
        if (!b.id) {
            Projects.updateCurrent({
                formState: Object.assign({}, f, {
                    batteryId: "",
                    batteryModel: ""
                })
            })
            return
        }
        const chem = (b.chemistry || "").toUpperCase()
        const tech = chem.indexOf("LFP") >= 0 ? "LiFePO4"
                   : (chem.indexOf("NMC") >= 0 ? "NMC" : (f.battTech || "NMC"))
        Projects.updateCurrent({
            offgridResult: {},
            formState: Object.assign({}, f, {
                batteryId: b.id,
                batteryModel: b.name || b.id,
                battKwh: b.energy_kwh || f.battKwh || 0,
                battTech: tech
            })
        })
        lastResult = {}
        recommendedBest = {}
        const m = battTech.model
        for (let i = 0; i < m.length; ++i) {
            if (m[i] === tech) { battTech.currentIndex = i; break }
        }
    }

    function syncFromProject() {
        loadedProjectId = Projects.currentId
        lastResult = Projects.currentProject.offgridResult || ({})
        const form = Projects.currentProject.formState || {}
        const en = Projects.currentProject.enedisImport || {}
        if (form.loadDayKwh !== undefined || form.loadNightKwh !== undefined) {
            dayField.text = String(form.loadDayKwh !== undefined ? form.loadDayKwh : 0)
            nightField.text = String(form.loadNightKwh !== undefined ? form.loadNightKwh : 0)
        } else if (en.loadDayKwh !== undefined || en.loadNightKwh !== undefined) {
            dayField.text = String(en.loadDayKwh || 0)
            nightField.text = String(en.loadNightKwh || 0)
        } else {
            const wh = form.dailyWh !== undefined ? Number(form.dailyWh)
                     : (lastResult.dailyConsumptionWh !== undefined ? Number(lastResult.dailyConsumptionWh) : 8000)
            const kwh = wh / 1000
            // Défaut ~55 % jour / 45 % nuit (21h–6h)
            dayField.text = String(Math.round(kwh * 0.55 * 10) / 10)
            nightField.text = String(Math.round(kwh * 0.45 * 10) / 10)
        }
        dodField.text = String(form.dod !== undefined ? form.dod : 80)
        covField.text = String(form.offgridCoverageTarget !== undefined ? form.offgridCoverageTarget
                               : (lastResult.coverageTarget !== undefined ? lastResult.coverageTarget : 95))
        deficitMax.text = String(form.maxDeficitDaysPct !== undefined ? form.maxDeficitDaysPct : 10)
        modeBox.currentIndex = form.offgridMode === "economic" ? 1 : 0
        if (form.battTech) {
            const m = battTech.model
            for (let i = 0; i < m.length; ++i) {
                if (m[i] === form.battTech) { battTech.currentIndex = i; break }
            }
        }
        if (form.batteryId) {
            for (let i = 0; i < offgridBatteryBox.model.length; ++i) {
                if (offgridBatteryBox.model[i].value === form.batteryId) {
                    offgridBatteryBox.currentIndex = i
                    break
                }
            }
        }
        const chosen = Catalog.getBattery(form.batteryId) || {}
        const bestKwh = Number((lastResult.best || {}).battKwh) || 0
        const chosenKwh = Number(chosen.energy_kwh) || 0
        const capacityMismatch = chosenKwh > 0 && Math.abs(chosenKwh - (Number(form.battKwh) || 0)) > 0.1
        const resultMismatch = chosenKwh > 0 && bestKwh > 0 && Math.abs(chosenKwh - bestKwh) > 0.1
        if (capacityMismatch || resultMismatch) {
            // Ancien projet/calcul avec une autre capacité : on répare la fiche
            // et on invalide le résultat obsolète (ex. 2 kWh au lieu de 75 kWh).
            const repaired = Object.assign({}, form, {
                battKwh: chosenKwh,
                batteryModel: chosen.name || form.batteryModel || ""
            })
            lastResult = {}
            recommendedBest = {}
            Projects.updateCurrent({ offgridResult: {}, formState: repaired })
        } else {
            recommendedBest = (lastResult && lastResult.best) ? lastResult.best : {}
        }
    }

    function run() {
        if (calculatingOffgrid) return
        const day = Number(dayField.text) || 0
        const night = Number(nightField.text) || 0
        if (day + night <= 0) {
            AppController.toast("Renseignez la conso jour et/ou nuit (kWh/j)", 3500)
            return
        }
        offgridInputs = offgridInputSignature()
        offgridRequest = AppController.calculateOffgridAsync({
            day: day, night: night, dod: Number(dodField.text),
            coverage: Number(covField.text), deficit: Number(deficitMax.text),
            mode: modeBox.currentValue, technology: battTech.currentText,
            batteryId: offgridBatteryBox.currentValue || ""
        })
        if (offgridRequest < 0) {
            AppController.toast("Calcul hors réseau indisponible pendant cette opération", 4500)
            return
        }
        calculatingOffgrid = true
    }

    Component.onCompleted: {
        syncFromProject()
    }

    OseFormResults {
        Layout.fillWidth: true

        OseStep {
            step: 1
            title: "Consommation jour / nuit"
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 12
                color: Theme.textDim
                text: "La nuit (21h–6h) n’a pas de production PV : la batterie doit couvrir cette part. Saisie manuelle ou import Enedis."
            }
            GridLayout {
                columns: 2
                Layout.fillWidth: true
                columnSpacing: 12; rowSpacing: 8
                Label { text: "Conso jour (6h–21h)" }
                OseInputUnit { id: dayField; text: "5"; unit: "kWh/j"; Layout.fillWidth: true }
                Label { text: "Conso nuit (21h–6h)" }
                OseInputUnit { id: nightField; text: "3"; unit: "kWh/j"; Layout.fillWidth: true }
                Label { text: "Total journalier" }
                Label {
                    text: root.dayNightTotal.toFixed(1) + " kWh/j"
                    font.weight: Font.DemiBold
                    color: Theme.primary
                }
            }
            OseBtn {
                text: root.importingEnedis ? "Lecture Enedis…" : "Importer Enedis → jour / nuit"
                kind: "outline"
                enabled: !root.importingEnedis
                onClicked: {
                    const path = AppController.openFileDialog("Enedis (*.csv *.txt *.zip);;Tous (*.*)")
                    if (!path) return
                    root.enedisProjectId = Projects.currentId
                    root.enedisInputs = root.enedisInputSignature()
                    root.importingEnedis = true
                    root.enedisRequest = Enedis.parseFileAsync(path)
                }
            }
        }

        OseStep {
            step: 2
            title: "Batterie & objectif"
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 12
                color: Theme.textDim
                text: {
                    const form = Projects.currentProject.formState || {}
                    if (form.panelModel)
                        return "Panneau projet : " + form.panelModel + " (" + (form.panelWp || "?") + " Wc)"
                    return "Astuce : choisissez un panneau dans Matériel pour caler l’implantation."
                }
            }
            OseBtn {
                text: "Bibliothèque matériel"
                kind: "outline"
                onClicked: AppController.openMateriel()
            }
            GridLayout {
                columns: 2
                Layout.fillWidth: true
                columnSpacing: 12; rowSpacing: 8
                Label { text: "Mode" }
                ComboBox {
                    id: modeBox
                    Layout.fillWidth: true
                    model: [
                        { label: "Autonomie max", value: "autonomy" },
                        { label: "Économique", value: "economic" }
                    ]
                    textRole: "label"
                    valueRole: "value"
                }
                Label { text: "DoD batterie" }
                OseInputUnit { id: dodField; text: "80"; unit: "%"; Layout.fillWidth: true }
                Label { text: "Couverture cible" }
                OseInputUnit { id: covField; text: "95"; unit: "%"; Layout.fillWidth: true }
                Label { text: "Déficit max" }
                OseInputUnit { id: deficitMax; text: "10"; unit: "% jours"; Layout.fillWidth: true }
                Label { text: "Tech. batterie" }
                ComboBox {
                    id: battTech
                    Layout.fillWidth: true
                    model: ["LiFePO4", "NMC", "Plomb gel"]
                    onActivated: root.applyBattTech()
                }
            }
            Label {
                text: modeBox.currentValue === "economic"
                      ? "Économique : coût minimal parmi les solutions respectant les objectifs."
                      : "Autonomie max : couverture maximale parmi les solutions respectant les objectifs."
                color: Theme.textDim; font.pixelSize: 12; wrapMode: Text.Wrap; Layout.fillWidth: true
            }
            Label { text: "Batterie catalogue (optionnel)"; color: Theme.textDim; font.pixelSize: 12 }
            RowLayout {
                Layout.fillWidth: true
                ComboBox {
                    id: offgridBatteryBox
                    Layout.fillWidth: true
                    model: {
                        let m = [{ label: "— Aucune / optimisation libre —", value: "" }]
                        const bs = Catalog.batteries || []
                        for (let i = 0; i < bs.length; ++i) {
                            m.push({
                                label: (bs[i].name || bs[i].id) + " · "
                                       + (bs[i].energy_kwh || "?") + " kWh · "
                                       + (bs[i].voltage_nominal_v || "?") + " V",
                                value: bs[i].id
                            })
                        }
                        return m
                    }
                    textRole: "label"
                    valueRole: "value"
                    onActivated: root.applyOffgridBattery()
                }
                OseBtn {
                    text: "Lib."
                    kind: "outline"
                    onClicked: AppController.openMateriel()
                }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 12
                color: root.selectedBattery().id ? Theme.primary : Theme.textDim
                text: root.selectedBattery().id
                      ? ("Batterie sélectionnée : " + (root.selectedBattery().name || root.selectedBattery().id)
                         + " · " + (root.selectedBattery().energy_kwh || "?") + " kWh")
                      : "Aucune batterie catalogue : l’optimiseur choisit la capacité."
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 12
                color: Theme.textDim
                text: {
                    const form = Projects.currentProject.formState || {}
                    const t = form.tilt !== undefined ? form.tilt : 30
                    const a = form.azimuth !== undefined ? form.azimuth : 0
                    return "Orientation prise depuis Lieu / Dimensionnement : tilt " + t + "° · azimut " + a + "°."
                }
            }
        }

        OseBtn {
            text: root.calculatingOffgrid ? "Calcul en cours…" : "Optimiser Ppeak × batterie"
            enabled: !root.calculatingOffgrid
            onClicked: root.run()
        }

        results: ColumnLayout {
            spacing: 10
            Flow {
                visible: lastResult.best !== undefined && lastResult.best !== null
                Layout.fillWidth: true
                spacing: 8
                KpiCard { title: "PV"; value: ((lastResult.best && lastResult.best.Ppeak) || 0) + " kWc"; width: Ui.isPhone ? (parent.width - 8) / 2 : implicitWidth }
                KpiCard { title: "Batterie"; value: (root.selectedBattery().energy_kwh || (lastResult.best && lastResult.best.battKwh) || 0) + " kWh"; width: Ui.isPhone ? (parent.width - 8) / 2 : implicitWidth }
                KpiCard {
                    title: "Couverture"
                    value: ((lastResult.best && lastResult.best.coverage) || 0) + " %"
                    width: Ui.isPhone ? (parent.width - 8) / 2 : implicitWidth
                }
            }
            Label {
                visible: !!(lastResult.loadSource)
                Layout.fillWidth: true
                font.pixelSize: 11
                color: Theme.textDim
                text: {
                    let s = "Charge : "
                    if (lastResult.loadSource === "enedis_halfhourly")
                        s += "profil Enedis journalier demi-horaire"
                    else if (lastResult.loadSource === "day_night")
                        s += "jour/nuit saisis"
                    else
                        s += "profil synthétique"
                    s += " · profil répété chaque jour, simulation demi-horaire"
                    s += " · " + (lastResult.dayKwhPerDay || 0) + " kWh jour / "
                       + (lastResult.nightKwhPerDay || 0) + " kWh nuit"
                    return s
                }
            }
            OseAlert {
                visible: !!(lastResult.best) && lastResult.meetsTarget === false
                kind: "warning"
                text: "Aucune configuration ne respecte à la fois la couverture cible et le maximum de jours déficitaires sur la grille explorée — recommandation : meilleure couverture possible."
            }
            OseCard {
                title: "Couverture mensuelle (batterie)"
                hint: {
                    const form = Projects.currentProject.formState || {}
                    const t = form.tilt !== undefined ? form.tilt : 30
                    const a = form.azimuth !== undefined ? form.azimuth : 0
                    let s = "Météo Lieu + orientation " + t + "°/" + a + "°"
                    if (lastResult.temporalShade)
                        s += " + ombrage site (demi-heures)"
                    else if (lastResult.shadeApplied)
                        s += " + pertes ombrage mensuelles"
                    else
                        s += " · pas d’ombrage site"
                    s += " · conso jour/nuit + SOC batterie."
                    return s
                }
                visible: !!(lastResult.best && lastResult.best.monthly)
                SimpleBarChart {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 180
                    unit: "% couverture"
                    decimals: 0
                    minScale: 100
                    values: {
                        const m = (lastResult.best && lastResult.best.monthly) || []
                        let out = []
                        for (let i = 0; i < m.length; ++i)
                            out.push(m[i].coverageRatio || 0)
                        return out
                    }
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    font.pixelSize: 11
                    color: Theme.textDim
                    visible: !!(lastResult.best && lastResult.best.monthly)
                    text: {
                        const m = (lastResult.best && lastResult.best.monthly) || []
                        if (!m.length) return ""
                        let s = "Prod moy. kWh/j : "
                        for (let i = 0; i < m.length; ++i) {
                            if (i) s += " · "
                            s += (m[i].name || ("M" + (i + 1))) + " "
                               + (m[i].solarDaily != null ? m[i].solarDaily : "—")
                        }
                        return s
                    }
                }
            }
            OseCard {
                title: "Heatmap candidats"
                hint: "Axes : puissance PV (lignes) × capacité batterie (colonnes)."
                visible: !!(lastResult.candidates && lastResult.candidates.length)
                OffgridHeatmap {
                    Layout.fillWidth: true
                    candidates: lastResult.candidates || []
                    recommended: root.recommendedBest
                    selected: lastResult.best || {}
                    onCellClicked: function (cand) {
                        lastResult = Object.assign({}, lastResult, { best: cand })
                        const form = Projects.currentProject.formState || {}
                        const sb = root.selectedBattery()
                        Projects.updateCurrent({
                            offgridResult: lastResult,
                            formState: Object.assign({}, form, {
                                Ppeak: cand.Ppeak,
                                battKwh: sb.energy_kwh || cand.battKwh
                            })
                        })
                        AppController.toast("Config " + cand.Ppeak + " kWc / " + cand.battKwh + " kWh")
                    }
                }
            }
        }
    }
}
