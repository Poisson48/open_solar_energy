import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "controls"

OseTabPage {
    id: root
    title: "Système PV"
    subtitle: "Production annuelle, stringing onduleur, finance."
    nextTabId: AppController.nextPrimaryTab()
    nextTabLabel: AppController.tabLabel(AppController.nextPrimaryTab())

    property var result: ({})
    property var stringing: ({})
    property var compatibility: ({})
    property bool showAllInverters: false
    property string projectPanelId: ""
    property string loadedProjectId: ""
    property bool formInitialized: false
    property bool calculating: false
    property int calculationRequest: -1
    property var inverterChoices: [{ label: "Générique 5 kVA", value: "" }]
    property string requestedInverterId: ""
    property int inverterChoicesRequest: -1
    property bool inverterChoicesBusy: false
    property bool inverterChoicesError: false
    property bool recommendationBusy: false
    property int recommendationRequest: -1
    enabled: !calculating

    function cancelRecommendation() {
        if (!recommendationBusy) return
        recommendationRequest = -1
        recommendationBusy = false
        Catalog.cancelInverterRecommendation()
    }

    function scheduleInverterChoices() {
        if (!formInitialized) return
        cancelRecommendation()
        inverterChoicesRequest = -1
        inverterChoicesError = false
        inverterChoicesBusy = true
        inverterChoicesTimer.restart()
    }
    onShowAllInvertersChanged: scheduleInverterChoices()
    Timer {
        id: inverterChoicesTimer
        interval: 60
        onTriggered: {
            const f = Projects.currentProject.formState || {}
            root.inverterChoicesRequest = Catalog.inverterChoicesAsync(
                panelBox.currentValue || f.panelId || "", f.batteryId || "",
                Number(f.panelCount) || 0, Number(f.Ppeak) || 3, Number(f.battKwh) || 0,
                root.showAllInverters, root.requestedInverterId)
        }
    }
    Connections {
        target: Catalog
        function onInvertersChanged() { root.scheduleInverterChoices() }
        function onPanelsChanged() { root.scheduleInverterChoices() }
        function onBatteriesChanged() { root.scheduleInverterChoices() }
        function onInverterRecommendationReady(requestId, inverter, error) {
            if (requestId !== root.recommendationRequest) return
            root.recommendationRequest = -1
            root.recommendationBusy = false
            if (error) {
                AppController.toast("Recommandation onduleur : " + error, 5000)
                return
            }
            if (!inverter || !inverter.id) {
                AppController.toast("Catalogue onduleurs vide — Matériel", 3500)
                return
            }
            for (let i = 0; i < invBox.model.length; ++i) {
                if (invBox.model[i].value === inverter.id) {
                    invBox.currentIndex = i
                    root.requestedInverterId = inverter.id
                    break
                }
            }
            root.runStringing()
            AppController.toast("Onduleur " + (inverter.model || inverter.id))
        }
        function onInverterChoicesReady(requestId, choices, error) {
            if (requestId !== root.inverterChoicesRequest) return
            root.inverterChoicesRequest = -1
            if (error) {
                root.inverterChoicesBusy = false
                root.inverterChoicesError = true
                AppController.toast("Vérification des onduleurs : " + error, 5000)
                return
            }
            root.inverterChoices = choices
            invBox.currentIndex = 0
            root.selectCombo(invBox, root.requestedInverterId)
            root.requestedInverterId = invBox.currentValue || ""
            root.runStringing()
            root.inverterChoicesBusy = false
        }
    }

    Connections {
        target: AppController
        function onGridCalculationFinished(requestId, ok, error, computed) {
            if (requestId !== root.calculationRequest)
                return
            root.calculationRequest = -1
            if (!ok) {
                AppController.toast("Calcul réseau : " + (error || "erreur inconnue"), 5000)
                root.syncFormFromProject()
                root.calculating = false
                return
            }
            root.result = computed
            root.runStringing()
            root.calculating = false
        }
    }

    function syncProjectPanel() {
        const id = (Projects.currentProject.formState || {}).panelId || ""
        projectPanelId = id
        panelBox.currentIndex = 0
        selectCombo(panelBox, id)
    }

    Connections {
        target: Projects
        function onCurrentChanged() {
            root.scheduleInverterChoices()
            if (root.formInitialized && Projects.currentId !== root.loadedProjectId) {
                root.syncFormFromProject()
                return
            }
            const id = (Projects.currentProject.formState || {}).panelId || ""
            if (id !== root.projectPanelId) {
                root.syncProjectPanel()
                root.runStringing()
            }
        }
    }

    function calc() {
        if (calculating || inverterChoicesBusy || inverterChoicesError)
            return
        const request = AppController.calculateGridAsync({
            Ppeak: Number(pField.text), losses: Number(lossField.text),
            tilt: Number(tiltField.text), azimuth: Number(azField.text),
            systemCost: Number(costField.text), kwhPrice: Number(priceField.text),
            panelId: panelBox.currentValue || "",
            inverterId: invBox.currentValue || "",
            batteryId: batteryBox.currentValue || ""
        })
        if (request < 0) {
            AppController.toast("Calcul réseau indisponible pour le moment", 3500)
            return
        }
        calculationRequest = request
        calculating = true
    }

    function runStringing() {
        const form = Projects.currentProject.formState || {}
        const actualPanel = Catalog.getPanel(panelBox.currentValue || form.panelId) || {}
        const actualInv = Catalog.getInverter(requestedInverterId) || {}
        const panel = Object.keys(actualPanel).length ? actualPanel : {
            voc: 49.5, vmp: 41, isc: 10.5, imp: 9.8, pmax: 400
        }
        const inv = Object.keys(actualInv).length ? actualInv : {
            maxInputV: 600, mpptMinV: 120, mpptMaxV: 550, maxInputI: 18, pac: 5, mpptCount: 2
        }
        const battery = Catalog.getBattery(batteryBox.currentValue || form.batteryId) || {}
        const panelWp = Number(panel.pmax || panel.wp) || 400
        const nPanels = Number(form.panelCount) > 0
                      ? Number(form.panelCount)
                      : Math.max(1, Math.round((Number(pField.text) || 3) * 1000 / panelWp))
        const batteryKwh = Number(battery.energy_kwh) || Number(form.battKwh) || 0
        stringing = Inverter.calcStringing(panel, inv)
        compatibility = Inverter.checkCompatibility(actualPanel, actualInv, battery, nPanels, batteryKwh)
    }

    function compatibilityText() {
        const c = root.compatibility || {}
        let lines = []
        const errs = c.errors || []
        const warns = c.warnings || []
        const infos = c.infos || []
        for (let i = 0; i < errs.length; ++i) lines.push("⛔ " + errs[i])
        for (let i = 0; i < warns.length; ++i) lines.push("⚠️ " + warns[i])
        for (let i = 0; i < infos.length; ++i) lines.push("ℹ️ " + infos[i])
        if (errs.length > 0 || warns.length > 0)
            lines.push("Sélection conservée : vous pouvez continuer, mais vérifiez ces points.")
        if (lines.length === 0 && (c.hasPanel || c.hasInverter))
            lines.push("✅ Panneaux et onduleur compatibles.")
        return lines.join("\n")
    }

    function applyBattery() {
        const b = Catalog.getBattery(batteryBox.currentValue) || {}
        const f = Projects.currentProject.formState || {}
        const chem = (b.chemistry || "").toUpperCase()
        const tech = chem.indexOf("LFP") >= 0 ? "LFP"
                   : (chem.indexOf("NMC") >= 0 ? "NMC" : (f.battTech || "NMC"))
        Projects.updateCurrent({
            formState: Object.assign({}, f, {
                batteryId: b.id || "",
                batteryModel: b.name || "",
                battKwh: b.energy_kwh || f.battKwh || 0,
                battTech: tech,
                offgridResult: {}
            })
        })
        root.runStringing()
    }

    function selectCombo(box, id) {
        if (!id || !box.model) return
        for (let i = 0; i < box.model.length; ++i) {
            if (box.model[i].value === id) {
                box.currentIndex = i
                return
            }
        }
    }

    function syncFormFromProject() {
        const project = Projects.currentProject || {}
        const form = project.formState || {}
        loadedProjectId = Projects.currentId
        pField.text = String(form.Ppeak || 3)
        tiltField.text = String(form.tilt !== undefined ? form.tilt : 30)
        azField.text = String(form.azimuth !== undefined ? form.azimuth : 0)
        costField.text = String(form.systemCost !== undefined ? form.systemCost : 3600)
        lossField.text = String(form.losses !== undefined ? form.losses : 14)
        priceField.text = String(form.gridKwhPrice !== undefined ? form.gridKwhPrice
                                 : form.priceBase !== undefined ? form.priceBase : 0.25)
        root.result = ({})
        root.stringing = ({})
        root.compatibility = ({})
        syncProjectPanel()
        requestedInverterId = form.inverterId || ""
        invBox.currentIndex = 0
        batteryBox.currentIndex = 0
        selectCombo(invBox, requestedInverterId)
        selectCombo(batteryBox, form.batteryId)
        if (form.panelId || form.inverterId || form.batteryId)
            root.runStringing()
    }

    Component.onDestruction: cancelRecommendation()
    Component.onCompleted: {
        syncFormFromProject()
        formInitialized = true
        scheduleInverterChoices()
    }

    OseFormResults {
        Layout.fillWidth: true

        OseStep {
            step: 1
            title: "Matériel"
            Label { text: "Panneau"; color: Theme.textDim }
            RowLayout {
                Layout.fillWidth: true
                ComboBox {
                    id: panelBox
                    Layout.fillWidth: true
                    model: {
                        let m = [{ label: "Générique 400 Wc", value: "" }]
                        const ps = Catalog.panels || []
                        for (let i = 0; i < ps.length; ++i) {
                            m.push({
                                label: (ps[i].fabricant || ps[i].brand || "") + " "
                                       + (ps[i].model || "") + " · " + (ps[i].wp || "") + " Wc",
                                value: ps[i].id
                            })
                        }
                        return m
                    }
                    textRole: "label"
                    valueRole: "value"
                    onModelChanged: root.syncProjectPanel()
                    onActivated: {
                        root.scheduleInverterChoices()
                        root.runStringing()
                    }
                }
                OseBtn { text: "Lib."; kind: "outline"; onClicked: AppController.openMateriel() }
            }
            Label { text: "Onduleur"; color: Theme.textDim }
            RowLayout {
                Layout.fillWidth: true
                ComboBox {
                    id: invBox
                    Layout.fillWidth: true
                    model: root.inverterChoices
                    enabled: !root.inverterChoicesBusy && !root.inverterChoicesError
                    textRole: "label"
                    valueRole: "value"
                    onActivated: {
                        root.cancelRecommendation()
                        root.requestedInverterId = currentValue || ""
                        root.runStringing()
                    }
                }
                OseBtn {
                    text: root.showAllInverters ? "Tous" : "✅ Compatibles"
                    kind: root.showAllInverters ? "outline" : "accent"
                    implicitHeight: 32
                    font.pixelSize: Theme.fontSizeCaption
                    leftPadding: 8
                    rightPadding: 8
                    ToolTip.visible: hovered
                    ToolTip.text: root.showAllInverters ? "Afficher aussi les onduleurs incompatibles"
                                                        : "Afficher uniquement les onduleurs compatibles"
                    onClicked: root.showAllInverters = !root.showAllInverters
                }
                OseBtn {
                    visible: root.inverterChoicesError
                    text: "Réessayer"
                    kind: "outline"
                    onClicked: root.scheduleInverterChoices()
                }
                OseBtn { text: "Lib."; kind: "outline"; onClicked: AppController.openMateriel() }
            }
            Label { text: "Batterie (optionnelle)"; color: Theme.textDim }
            RowLayout {
                Layout.fillWidth: true
                ComboBox {
                    id: batteryBox
                    Layout.fillWidth: true
                    model: {
                        let m = [{ label: "Aucune / saisie manuelle", value: "" }]
                        const bs = Catalog.batteries || []
                        for (let i = 0; i < Math.min(bs.length, 120); ++i) {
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
                    onActivated: root.applyBattery()
                }
                OseBtn { text: "Lib."; kind: "outline"; onClicked: AppController.openMateriel() }
            }
            OseAlert {
                visible: !!root.compatibility && (root.compatibility.hasPanel || root.compatibility.hasInverter)
                kind: root.compatibility.status === "danger" ? "danger"
                    : root.compatibility.status === "warning" ? "warning" : "success"
                text: root.compatibilityText()
            }
        }

        OseStep {
            step: 2
            title: "Système"
            GridLayout {
                columns: 2
                Layout.fillWidth: true
                columnSpacing: 12; rowSpacing: 8
                Label { text: "Puissance" }
                OseInputUnit { id: pField; text: String((Projects.currentProject.formState || {}).Ppeak || 3); unit: "kWc"; Layout.fillWidth: true; onTextChanged: root.cancelRecommendation() }
                Label { text: "Inclinaison" }
                OseInputUnit { id: tiltField; text: String((Projects.currentProject.formState || {}).tilt || 30); unit: "°"; Layout.fillWidth: true }
                Label { text: "Azimut" }
                OseInputUnit { id: azField; text: String((Projects.currentProject.formState || {}).azimuth || 0); unit: "°"; Layout.fillWidth: true }
                Label { text: "Pertes" }
                OseInputUnit { id: lossField; text: "14"; unit: "%"; Layout.fillWidth: true }
                Label { text: "Coût système" }
                OseInputUnit { id: costField; text: String((Projects.currentProject.formState || {}).systemCost || 3600); unit: "€"; Layout.fillWidth: true }
                Label { text: "Prix kWh" }
                OseInputUnit { id: priceField; text: "0.25"; unit: "€"; Layout.fillWidth: true }
            }
        }

        OseBtn {
            text: root.calculating ? "Calcul en cours…"
                  : root.inverterChoicesBusy ? "Vérification des onduleurs…" : "Calculer"
            enabled: !root.inverterChoicesBusy && !root.inverterChoicesError
            onClicked: root.calc()
        }
        RowLayout {
            OseBtn {
                text: "Export CSV production"
                kind: "outline"
                visible: !!(result.monthly && result.monthly.length)
                onClicked: {
                    let csv = "mois,E_kWh\n"
                    const m = result.monthly || []
                    for (let i = 0; i < m.length; ++i)
                        csv += (i + 1) + "," + (m[i].E_month || 0) + "\n"
                    if (AppController.saveTextFile("production-mensuelle.csv", csv))
                        AppController.toast("CSV enregistré")
                }
            }
            OseBtn {
                text: "Appliquer → Dim."
                kind: "flat"
                visible: !!result.E_annual
                onClicked: {
                    const form = Projects.currentProject.formState || {}
                    Projects.updateCurrent({
                        formState: Object.assign({}, form, {
                            Ppeak: Number(pField.text),
                            tilt: Number(tiltField.text),
                            azimuth: Number(azField.text),
                            systemCost: Number(costField.text)
                        })
                    })
                    AppController.currentTab = "sizing"
                    AppController.toast("Paramètres envoyés au Dim.")
                }
            }
            OseBtn {
                text: root.recommendationBusy ? "Recherche en cours…" : "Reco onduleur auto"
                kind: "outline"
                enabled: !root.inverterChoicesBusy && !root.inverterChoicesError && !root.recommendationBusy
                onClicked: {
                    root.recommendationBusy = true
                    root.recommendationRequest = Catalog.recommendInverterAsync(Number(pField.text) || 3)
                }
            }
        }

        results: ColumnLayout {
            spacing: 10
            RowLayout {
                visible: !!result.E_annual
                spacing: 8
                KpiCard { title: "Production"; value: result.E_annual + " kWh" }
                KpiCard { title: "Performance ratio"; value: result.PR !== undefined ? (result.PR * 100).toFixed(1) + " %" : "—" }
            }
            Label {
                visible: result.energyMode === "fast"
                text: "Estimation mensuelle : écrêtage de l’onduleur non simulé."
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
            }
            RowLayout {
                visible: !!result.E_annual
                spacing: 8
                KpiCard { title: "LCOE"; value: (result.LCOE || 0).toFixed(3) + " €" }
                KpiCard { title: "Rendement"; value: result.specificYield + " kWh/kWc" }
            }
            RowLayout {
                visible: result.payback !== undefined
                spacing: 8
                KpiCard { title: "Payback"; value: (result.payback || "—") + " ans" }
                KpiCard { title: "VAN"; value: Math.round(result.npv || 0) + " €" }
            }
            Label {
                visible: result.financeBasis === "assumed_self_use"
                text: "VAN et retour estimés avec 55 % autoconsommés et 45 % injectés, sans simulation de la consommation."
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
            }
            Label {
                visible: result.incentive !== undefined
                text: "Prime autoconsommation estimée : " + Math.round(result.incentive || 0) + " €"
                color: Theme.primary
                font.weight: Font.DemiBold
            }
            SimpleBarChart {
                Layout.fillWidth: true
                Layout.preferredHeight: 180
                visible: !!(result.monthly && result.monthly.length)
                unit: "kWh"
                decimals: 0
                values: {
                    const m = result.monthly || []
                    let out = []
                    for (let i = 0; i < m.length; ++i) out.push(m[i].E_month || 0)
                    return out
                }
            }
            OseCard {
                title: "Stringing onduleur"
                visible: !!(stringing.options && stringing.options.length)
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    font.pixelSize: 12
                    color: Theme.textDim
                    text: {
                        const opts = stringing.options || []
                        let s = "Série " + stringing.minSeries + "–" + stringing.maxSeries
                              + " · parallèle max " + stringing.maxParallel + "\n"
                        for (let i = 0; i < Math.min(6, opts.length); ++i) {
                            const o = opts[i]
                            s += o.series + "s × " + o.parallel + "p → " + o.panels
                               + " modules · " + o.dcPowerW + " Wc · ratio " + o.dcAcRatio + "\n"
                        }
                        return s
                    }
                }
            }
        }
    }
}
