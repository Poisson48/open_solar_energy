import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "controls"

OseTabPage {
    id: root
    title: "Analyse horaire"
    subtitle: "Journée type, année, ou horizon 30 ans @ 30 min avec ombrage site + batterie."
    nextTabId: AppController.nextPrimaryTab()
    nextTabLabel: AppController.tabLabel(AppController.nextPrimaryTab())

    property var result: Projects.currentProject.hourlyResult || ({})
    property var yearResult: Projects.currentProject.hourlyYear || ({})
    property var horizonResult: Projects.currentProject.horizonResult || ({})
    property bool _syncing: false
    property bool calculating: false
    property string calcStatus: ""
    property int yearRequest: -1
    property int horizonRequest: -1
    property string calculationProjectId: ""
    /** day | year | horizon — un seul mode affiché à la fois */
    property string analysisMode: "day"

    readonly property var monthNames: [
        "Janvier", "Février", "Mars", "Avril", "Mai", "Juin",
        "Juillet", "Août", "Septembre", "Octobre", "Novembre", "Décembre"
    ]

    readonly property real dayNightTotal: (Number(dayField.text) || 0) + (Number(nightField.text) || 0)

    readonly property string modeTitle: {
        if (analysisMode === "year") return "Année complète (12 mois)"
        if (analysisMode === "horizon") return "Horizon 30 ans @ 30 min"
        return "Journée type — " + monthBox.currentText
    }

    function setMode(m) {
        analysisMode = m
        if (m === "day")
            tryAutoSimulate()
        else if (m === "year") {
            if (!(yearResult.months && yearResult.months.length))
                simulateYear()
        } else if (m === "horizon") {
            if (!(horizonResult && horizonResult.ok))
                simulateHorizon30()
        }
    }

    function syncFromProject() {
        _syncing = true
        const form = Projects.currentProject.formState || {}
        const off = Projects.currentProject.offgridResult || {}
        const sizing = (Projects.currentProject.sizingResult || {}).best || {}
        const grid = (Projects.currentProject.gridResult || {}).best || {}
        const en = Projects.currentProject.enedisImport || {}

        const p = form.Ppeak !== undefined ? form.Ppeak
               : (off.best && off.best.Ppeak !== undefined ? off.best.Ppeak
               : (sizing.Ppeak !== undefined ? sizing.Ppeak
               : (grid.Ppeak !== undefined ? grid.Ppeak : 3)))
        pField.text = String(p)

        const batt = form.battKwh !== undefined ? form.battKwh
                   : (off.best && off.best.battKwh !== undefined ? off.best.battKwh : 0)
        battField.text = String(batt)

        dodField.text = String(form.dod !== undefined ? form.dod : 80)

        let dayK = form.loadDayKwh
        let nightK = form.loadNightKwh
        if (dayK === undefined && nightK === undefined) {
            if (en.loadDayKwh !== undefined || en.loadNightKwh !== undefined) {
                dayK = en.loadDayKwh || 0
                nightK = en.loadNightKwh || 0
            } else if (form.dailyWh !== undefined) {
                const kwh = Number(form.dailyWh) / 1000
                dayK = Math.round(kwh * 0.55 * 10) / 10
                nightK = Math.round(kwh * 0.45 * 10) / 10
            } else {
                dayK = 6
                nightK = 4
            }
        }
        dayField.text = String(dayK !== undefined ? dayK : 0)
        nightField.text = String(nightK !== undefined ? nightK : 0)

        if (form.analysisMonth >= 1 && form.analysisMonth <= 12)
            monthBox.currentIndex = form.analysisMonth - 1
        else
            monthBox.currentIndex = 5 // Juin

        useEnedis.checked = !!(en.halfHourly && en.halfHourlyProfile)
        _syncing = false
    }

    function persistForm() {
        if (_syncing) return
        const form = Projects.currentProject.formState || {}
        const dayK = Number(dayField.text) || 0
        const nightK = Number(nightField.text) || 0
        Projects.updateCurrent({
            formState: Object.assign({}, form, {
                Ppeak: Number(pField.text) || 0,
                battKwh: Number(battField.text) || 0,
                dod: Number(dodField.text),
                loadDayKwh: dayK,
                loadNightKwh: nightK,
                dailyWh: Math.round((dayK + nightK) * 1000),
                analysisMonth: monthBox.currentIndex + 1
            })
        })
    }

    function hasChartData() {
        return !!(result && result.hours && result.hours.length)
    }

    function tryAutoSimulate() {
        if (analysisMode !== "day") return
        const weather = Projects.currentProject.weatherData || []
        if (!weather.length) return
        if (dayNightTotal <= 0) return
        simulate()
    }

    function baseParams() {
        const weather = Projects.currentProject.weatherData || []
        const loc = Projects.currentProject.location || {}
        if (!Number.isFinite(loc.lat) || Math.abs(loc.lat) > 90
                || !Number.isFinite(loc.lon) || Math.abs(loc.lon) > 180) {
            AppController.toast("Renseignez les coordonnées du site dans Lieu avant le calcul.", 4500)
            return null
        }
        persistForm()
        const form = Projects.currentProject.formState || {}
        const site = Projects.currentProject.siteSurvey || {}
        const enedis = Projects.currentProject.enedisImport || {}
        let dayK = Number(dayField.text) || 0
        let nightK = Number(nightField.text) || 0
        if (useEnedis.checked && enedis.loadDayKwh !== undefined) {
            dayK = Number(enedis.loadDayKwh) || 0
            nightK = Number(enedis.loadNightKwh) || 0
        }
        const daily = dayK + nightK
        if (daily <= 0) {
            AppController.toast("Renseignez la conso jour et/ou nuit", 3500)
            return null
        }
        return {
            weather: weather,
            loc: loc,
            form: form,
            site: site,
            enedis: enedis,
            daily: daily,
            dayShare: daily > 0 ? dayK / daily : 0.55,
            dayK: dayK,
            nightK: nightK
        }
    }

    function simulate() {
        const b = baseParams()
        if (!b) return
        if (b.weather.length !== 12) {
            AppController.toast("Chargez les 12 mois de météo pour le profil journalier", 3500)
            return
        }
        const month = monthBox.currentIndex + 1
        const w = b.weather[month - 1] || b.weather[0]
        const computed = Hourly.analyzeMonth({
            lat: b.loc.lat,
            month: month,
            GHI: w.GHI, DHI: w.DHI,
            T_avg: w.T_avg !== undefined ? w.T_avg : (w.temp !== undefined ? w.temp : 15),
            Ppeak: Number(pField.text),
            tilt: b.form.tilt !== undefined ? b.form.tilt : 30,
            azimuth: b.form.azimuth !== undefined ? b.form.azimuth : 0,
            losses: Number(b.form.losses !== undefined ? b.form.losses : 14),
            lossTree: b.form.lossTree || undefined,
            dailyKwh: b.daily,
            dayShare: b.dayShare,
            battKwh: Number(battField.text),
            dod: Number(dodField.text),
            halfHourlyKeep: b.site.halfHourlyKeep || [],
            monthlyLoss: b.site.monthlyLoss || [],
            annualLossPct: b.site.annualLossPct || 0
        })
        if (computed.ok === false) {
            AppController.toast("Analyse horaire : " + (computed.error || "erreur inconnue"), 5000)
            return
        }
        result = computed
        Projects.updateCurrent({ hourlyResult: result })
    }

    function simulateYear() {
        if (root.calculating) return
        const b = baseParams()
        if (!b) return
        root.calculating = true
        root.calcStatus = (b.form.energyMode === "study")
                          ? "Calcul année étude (archive horaire)…"
                          : "Calcul année (12 mois)…"
        calculationProjectId = Projects.currentId
        {
                const losses = Number(b.form.losses !== undefined ? b.form.losses : 14)
                const energyMode = b.form.energyMode || "study"
                const hourly = Projects.currentProject.hourlyWeatherData || {}
                const keep = b.site.halfHourlyKeep || []
                const params = {
                    lat: b.loc.lat,
                    lon: b.loc.lon || 0,
                    weatherData: b.weather,
                    hourlyWeatherData: hourly,
                    energyMode: energyMode,
                    Ppeak: Number(pField.text),
                    tilt: b.form.tilt !== undefined ? b.form.tilt : 30,
                    azimuth: b.form.azimuth || 0,
                    losses: losses,
                    lossTree: b.form.lossTree || undefined,
                    dailyKwh: b.daily,
                    dayShare: b.dayShare,
                    battKwh: Number(battField.text),
                    dod: Number(dodField.text),
                    halfHourlyKeep: keep,
                    monthlyLoss: b.site.monthlyLoss || [],
                    annualLossPct: b.site.annualLossPct || 0,
                    useInverterModel: energyMode === "study" && !!b.form.useInverterModel,
                    pacNom: Number(b.form.pacNom) || Number(pField.text) * 0.9,
                    etaEuro: Number(b.form.etaEuro) || 0.97,
                    thermal: b.form.thermal || { model: energyMode === "study" ? "uValue" : "noct",
                                                 U: Number(b.form.mountU) || 29,
                                                 wind: b.form.wind !== undefined ? Number(b.form.wind) : 1 }
                }
                yearRequest = Hourly.analyzeYearAsync(params)
        }
    }

    function simulateHorizon30() {
        if (root.calculating) return
        const b = baseParams()
        if (!b) return
        root.calculating = true
        root.calcStatus = (b.form.energyMode === "study")
                          ? "Horizon 30 ans (archive horaire)…"
                          : "Horizon 30 ans @ 30 min…"
        calculationProjectId = Projects.currentId
        {
                const losses = Number(b.form.losses !== undefined ? b.form.losses : 14)
                const energyMode = b.form.energyMode || "study"
                const hourly = Projects.currentProject.hourlyWeatherData || {}
                const keep = b.site.halfHourlyKeep || []
                horizonRequest = Horizon.simulateAsync({
                    lat: b.loc.lat,
                    lon: b.loc.lon || 0,
                    weatherData: b.weather,
                    hourlyWeatherData: hourly,
                    energyMode: energyMode,
                    halfHourlyKeep: keep,
                    monthlyLoss: b.site.monthlyLoss || [],
                    annualLossPct: b.site.annualLossPct || 0,
                    Ppeak: Number(pField.text),
                    tilt: Number(b.form.tilt !== undefined ? b.form.tilt : 30),
                    azimuth: Number(b.form.azimuth || 0),
                    losses: losses,
                    lossTree: b.form.lossTree || undefined,
                    dailyKwh: b.daily,
                    dayShare: b.dayShare,
                    battKwh: Number(battField.text),
                    dod: Number(dodField.text),
                    years: 30,
                    stepMin: 30,
                    useInverterModel: energyMode === "study" && !!b.form.useInverterModel,
                    pacNom: Number(b.form.pacNom) || Number(pField.text) * 0.9,
                    etaEuro: Number(b.form.etaEuro) || 0.97,
                    thermal: b.form.thermal || { model: energyMode === "study" ? "uValue" : "noct",
                                                 U: Number(b.form.mountU) || 29,
                                                  wind: b.form.wind !== undefined ? Number(b.form.wind) : 1 }
                })
        }
    }

    Connections {
        target: Hourly
        function onYearReady(requestId, value) {
            if (requestId !== root.yearRequest) return
            root.yearRequest = -1
            root.calcStatus = ""
            if (Projects.currentId !== root.calculationProjectId) {
                root.calculating = false
                return
            }
            if (value.ok === false) {
                root.calculating = false
                AppController.toast("Calcul annuel : " + (value.error || "erreur inconnue"), 5000)
                return
            }
            root.yearResult = value
            Projects.updateCurrent({ hourlyYear: value })
            const modeLabel = value.mode === "study" ? "étude TMY" : "rapide mensuel"
            AppController.toast("12 mois (" + modeLabel + ") — PV "
                                + Math.round(value.pvYear || value.E_annual || 0) + " kWh"
                                + (value.clippedKwh ? " · clip " + value.clippedKwh + " kWh" : "")
                                + (value.elapsedMs ? (" · " + value.elapsedMs + " ms") : ""))
            root.calculating = false
        }
    }
    Connections {
        target: Horizon
        function onSimulationReady(requestId, value) {
            if (requestId !== root.horizonRequest) return
            root.horizonRequest = -1
            root.calcStatus = ""
            if (Projects.currentId !== root.calculationProjectId) {
                root.calculating = false
                return
            }
            if (value.ok === false) {
                root.calculating = false
                AppController.toast("Simulation : " + (value.error || "erreur inconnue"), 5000)
                return
            }
            root.horizonResult = value
            Projects.updateCurrent({ horizonResult: value })
            AppController.toast((value.mode === "study" ? "30 ans étude" : "30 ans")
                                + " @ 30 min : " + (value.steps || 0) + " pas en "
                                + (value.elapsedMs || 0) + " ms — couverture "
                                + (value.coveragePct || 0) + " %", 4500)
            root.calculating = false
        }
    }

    Component.onCompleted: {
        syncFromProject()
        Qt.callLater(tryAutoSimulate)
    }

    OseFormResults {
        Layout.fillWidth: true

        OseStep {
            step: 1
            title: "Paramètres (repris du projet)"
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 12
                color: Theme.textDim
                text: "Prérempli depuis Hors réseau / Dimensionnement. Toute modification est reportée dans les autres onglets."
            }
            GridLayout {
                columns: 2
                Layout.fillWidth: true
                columnSpacing: 12; rowSpacing: 8

                Label { text: "Mois"; visible: root.analysisMode === "day" }
                ComboBox {
                    id: monthBox
                    visible: root.analysisMode === "day"
                    Layout.fillWidth: true
                    model: root.monthNames
                    onActivated: {
                        root.persistForm()
                        root.tryAutoSimulate()
                    }
                }

                Label { text: "Ppeak" }
                OseInputUnit {
                    id: pField
                    text: "3"
                    unit: "kWc"
                    Layout.fillWidth: true
                    onEditingFinished: { root.persistForm(); root.tryAutoSimulate() }
                }

                Label { text: "Conso jour (6h–21h)" }
                OseInputUnit {
                    id: dayField
                    text: "6"
                    unit: "kWh/j"
                    Layout.fillWidth: true
                    onEditingFinished: { root.persistForm(); root.tryAutoSimulate() }
                }

                Label { text: "Conso nuit (21h–6h)" }
                OseInputUnit {
                    id: nightField
                    text: "4"
                    unit: "kWh/j"
                    Layout.fillWidth: true
                    onEditingFinished: { root.persistForm(); root.tryAutoSimulate() }
                }

                Label { text: "Total journalier" }
                Label {
                    text: root.dayNightTotal.toFixed(1) + " kWh/j"
                    font.weight: Font.DemiBold
                    color: Theme.primary
                }

                Label { text: "Batterie" }
                OseInputUnit {
                    id: battField
                    text: "0"
                    unit: "kWh"
                    Layout.fillWidth: true
                    onEditingFinished: { root.persistForm(); root.tryAutoSimulate() }
                }

                Label { text: "DoD" }
                OseInputUnit {
                    id: dodField
                    text: "80"
                    unit: "%"
                    Layout.fillWidth: true
                    onEditingFinished: { root.persistForm(); root.tryAutoSimulate() }
                }
            }

            CheckBox {
                id: useEnedis
                text: "Utiliser profil Enedis jour/nuit si disponible"
                checked: false
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 11
                color: Theme.textDim
                text: {
                    const form = Projects.currentProject.formState || {}
                    const t = form.tilt !== undefined ? form.tilt : 30
                    const a = form.azimuth !== undefined ? form.azimuth : 0
                    return "Orientation (Lieu) : tilt " + t + "° · azimut " + a + "° · ombrage site repris automatiquement."
                }
            }
        }

        OseStep {
            step: 2
            title: "Type d’analyse"
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 12
                color: Theme.textDim
                text: "Choisissez un mode — les graphiques s’affichent "
                      + (Ui.isPhone ? "plus bas." : "à droite.")
            }
            Flow {
                Layout.fillWidth: true
                spacing: 6
                OseBtn {
                    text: "Journée"
                    kind: root.analysisMode === "day" ? "primary" : "outline"
                    onClicked: root.setMode("day")
                }
                OseBtn {
                    text: "Année"
                    kind: root.analysisMode === "year" ? "primary" : "outline"
                    onClicked: root.setMode("year")
                }
                OseBtn {
                    text: "30 ans"
                    kind: root.analysisMode === "horizon" ? "primary" : "outline"
                    onClicked: root.setMode("horizon")
                }
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 13
                font.weight: Font.DemiBold
                color: Theme.primary
                text: "Affiché : " + root.modeTitle
            }
            OseBtn {
                Layout.fillWidth: true
                enabled: !root.calculating
                text: {
                    if (root.calculating) return "Calcul en cours…"
                    if (root.analysisMode === "year") return "Recalculer les 12 mois"
                    if (root.analysisMode === "horizon") return "Recalculer 30 ans @ 30 min"
                    return "Recalculer " + monthBox.currentText
                }
                onClicked: {
                    if (root.analysisMode === "year") root.simulateYear()
                    else if (root.analysisMode === "horizon") root.simulateHorizon30()
                    else root.simulate()
                }
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 4
                visible: root.calculating
                ProgressBar {
                    Layout.fillWidth: true
                    indeterminate: true
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    font.pixelSize: 12
                    color: Theme.textDim
                    text: root.calcStatus || "Calcul…"
                }
            }
        }

        results: ColumnLayout {
            spacing: 8

            OseAlert {
                visible: !(Projects.currentProject.weatherData || []).length
                kind: "warning"
                text: "Pas de météo projet — chargez-en une dans Lieu et météo."
            }

            // ── Mode journée ──
            ColumnLayout {
                visible: root.analysisMode === "day"
                spacing: 8
                Layout.fillWidth: true

                OseAlert {
                    visible: (Projects.currentProject.weatherData || []).length > 0 && !root.hasChartData()
                    kind: "info"
                    text: "Calcul de la journée type en cours ou indisponible — vérifiez météo et conso."
                }
                Label {
                    visible: root.hasChartData()
                    text: root.modeTitle
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    color: Theme.text
                }
                RowLayout {
                    visible: root.hasChartData()
                    spacing: 8
                    KpiCard { title: "PV"; value: (result.pvTotal || 0) + " kWh" }
                    KpiCard { title: "Charge"; value: (result.loadTotal || 0) + " kWh" }
                }
                RowLayout {
                    visible: root.hasChartData()
                    spacing: 8
                    KpiCard {
                        title: "Taux autoconso"
                        value: (result.autoconsoRate || 0) + " %"
                        subtitle: "part de la prod."
                    }
                    KpiCard {
                        title: "Couverture"
                        value: {
                            const load = Number(result.loadTotal) || 0
                            const ac = Number(result.autoconso) || 0
                            if (load <= 0) return "—"
                            return (Math.round(ac / load * 1000) / 10) + " %"
                        }
                        subtitle: "part de la charge"
                    }
                }
                RowLayout {
                    visible: root.hasChartData()
                    spacing: 8
                    KpiCard { title: "Autoconso"; value: (result.autoconso || 0) + " kWh" }
                    KpiCard { title: "Surplus"; value: (result.surplus || 0) + " kWh" }
                }
                Label {
                    visible: root.hasChartData()
                    text: "Production PV (heure par heure)"
                    font.pixelSize: 12; color: Theme.textDim
                }
                SimpleBarChart {
                    visible: root.hasChartData()
                    Layout.fillWidth: true; Layout.preferredHeight: 160
                    unit: "kWh"
                    decimals: 2
                    values: {
                        const h = result.hours || []
                        let out = []
                        for (let i = 0; i < h.length; ++i) out.push(h[i].pv || 0)
                        return out
                    }
                }
                Label {
                    visible: root.hasChartData()
                    text: "Consommation"
                    font.pixelSize: 12; color: Theme.textDim
                }
                SimpleBarChart {
                    visible: root.hasChartData()
                    Layout.fillWidth: true; Layout.preferredHeight: 160
                    unit: "kWh"
                    decimals: 2
                    barColor: Theme.accent
                    values: {
                        const h = result.hours || []
                        let out = []
                        for (let i = 0; i < h.length; ++i) out.push(h[i].conso || 0)
                        return out
                    }
                }
                Label {
                    text: "SOC batterie"
                    font.pixelSize: 12; color: Theme.textDim
                    visible: root.hasChartData() && Number(battField.text) > 0
                }
                SimpleBarChart {
                    Layout.fillWidth: true; Layout.preferredHeight: 140
                    visible: root.hasChartData() && Number(battField.text) > 0
                    unit: "kWh SOC"
                    decimals: 1
                    barColor: Theme.primaryLight
                    values: {
                        const h = result.hours || []
                        let out = []
                        for (let i = 0; i < h.length; ++i) out.push(h[i].soc || 0)
                        return out
                    }
                }
                Label {
                    visible: root.hasChartData() && Number(battField.text) <= 0
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    font.pixelSize: 12
                    color: Theme.textDim
                    text: "Pas de batterie (0 kWh) — SOC masqué. Repris de Hors réseau si dimensionné."
                }
            }

            // ── Mode année ──
            ColumnLayout {
                visible: root.analysisMode === "year"
                spacing: 8
                Layout.fillWidth: true

                Label {
                    text: root.modeTitle
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    color: Theme.text
                }
                OseAlert {
                    visible: !(yearResult.months && yearResult.months.length)
                    kind: "info"
                    text: "Pas encore de synthèse annuelle — lancez le recalcul."
                }
                RowLayout {
                    visible: !!(yearResult.months && yearResult.months.length)
                    KpiCard { title: "PV/an"; value: Math.round(yearResult.pvYear || 0) + " kWh" }
                    KpiCard { title: "Autoconso"; value: (yearResult.autoconsoRate || 0) + " %" }
                }
                Label {
                    visible: !!(yearResult.months && yearResult.months.length)
                    text: "PV jour type / mois"
                    font.pixelSize: 12; color: Theme.textDim
                }
                SimpleBarChart {
                    visible: !!(yearResult.months && yearResult.months.length)
                    Layout.fillWidth: true
                    Layout.preferredHeight: 180
                    unit: "kWh/j"
                    decimals: 1
                    labels: root.monthNames
                    values: {
                        const m = yearResult.months || []
                        let out = []
                        for (let i = 0; i < m.length; ++i) out.push(m[i].pvTotal || 0)
                        return out
                    }
                }
                Label {
                    visible: !!(yearResult.months && yearResult.months.length)
                    text: "Autoconso % / mois"
                    font.pixelSize: 12; color: Theme.textDim
                }
                SimpleBarChart {
                    visible: !!(yearResult.months && yearResult.months.length)
                    Layout.fillWidth: true
                    Layout.preferredHeight: 160
                    unit: "%"
                    decimals: 0
                    barColor: Theme.accent
                    labels: root.monthNames
                    values: {
                        const m = yearResult.months || []
                        let out = []
                        for (let i = 0; i < m.length; ++i) out.push(m[i].autoconsoRate || 0)
                        return out
                    }
                }
            }

            // ── Mode 30 ans ──
            ColumnLayout {
                visible: root.analysisMode === "horizon"
                spacing: 8
                Layout.fillWidth: true

                Label {
                    text: root.modeTitle
                    font.pixelSize: 14
                    font.weight: Font.DemiBold
                    color: Theme.text
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    font.pixelSize: 12
                    color: Theme.textDim
                    text: horizonResult.shadeApplied
                          ? "Ombrage site (demi-heures) + batterie · pas de 30 min."
                          : "Sans masque d’ombrage · pas de 30 min."
                    visible: !!(horizonResult && horizonResult.ok)
                }
                OseAlert {
                    visible: !(horizonResult && horizonResult.ok)
                    kind: "info"
                    text: "Pas encore de simulation 30 ans — lancez le recalcul."
                }
                Flow {
                    visible: !!(horizonResult && horizonResult.ok)
                    Layout.fillWidth: true
                    spacing: 8
                    KpiCard { title: "Pas"; value: String(horizonResult.steps || 0) }
                    KpiCard { title: "Temps"; value: (horizonResult.elapsedMs || 0) + " ms" }
                    KpiCard { title: "Couverture"; value: (horizonResult.coveragePct || 0) + " %" }
                    KpiCard { title: "PV 30 ans"; value: Math.round((horizonResult.pvTotal || 0) / 1000) + " MWh" }
                    KpiCard { title: "Déficit/an"; value: (horizonResult.avgDeficitDaysPerYear || 0) + " j" }
                }
                Label {
                    visible: !!(horizonResult && horizonResult.ok)
                    text: "Couverture annuelle (%)"
                    font.pixelSize: 12; color: Theme.textDim
                }
                SimpleBarChart {
                    visible: !!(horizonResult && horizonResult.ok)
                    Layout.fillWidth: true
                    Layout.preferredHeight: 180
                    unit: "%"
                    decimals: 0
                    minScale: 100
                    values: {
                        const ys = horizonResult.yearSeries || []
                        let out = []
                        for (let i = 0; i < ys.length; ++i) out.push(ys[i].coverage || 0)
                        return out
                    }
                }
                Label {
                    visible: !!(horizonResult && horizonResult.ok)
                    text: "Production PV annuelle (kWh)"
                    font.pixelSize: 12; color: Theme.textDim
                }
                SimpleBarChart {
                    visible: !!(horizonResult && horizonResult.ok)
                    Layout.fillWidth: true
                    Layout.preferredHeight: 160
                    unit: "kWh"
                    decimals: 0
                    barColor: Theme.accent
                    values: {
                        const ys = horizonResult.yearSeries || []
                        let out = []
                        for (let i = 0; i < ys.length; ++i) out.push(ys[i].pv || 0)
                        return out
                    }
                }
            }
        }
    }
}
