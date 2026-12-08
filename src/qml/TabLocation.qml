import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import OpenSolarEnergy
import "controls"

OseTabPage {
    id: root
    title: "Lieu et météo"
    subtitle: "Carte, adresse, météo Open-Meteo / PVGIS. Les données alimentent tous les calculs."
    nextTabId: AppController.nextPrimaryTab()
    nextTabLabel: AppController.tabLabel(AppController.nextPrimaryTab())

    property real zoom: 13
    property real mapLat: Number(latField.text) || 43.6045
    property real mapLon: Number(lonField.text) || 1.444
    property bool locked: false
    property bool syncingFields: false

    /** ~200 m — au-delà, météo / pente DEM ne sont plus valables pour ce lieu. */
    readonly property real placeCoordTol: 0.002

    readonly property var projectWeather: Projects.currentProject.weatherData || []
    readonly property var projectWeatherMeta: Projects.currentProject.weatherMeta || {}
    readonly property var projectTerrain: Projects.currentProject.terrain || {}
    readonly property bool hasWeather: projectWeather.length >= 12
    readonly property bool hasTerrain: projectTerrain.ok === true
            || projectTerrain.tilt !== undefined
    readonly property bool weatherMatchesPlace: {
        if (!hasWeather) return false
        const meta = projectWeatherMeta
        if (meta.lat === undefined || meta.lon === undefined) return true
        const lat = Number(latField.text)
        const lon = Number(lonField.text)
        return Math.abs(lat - Number(meta.lat)) <= placeCoordTol
               && Math.abs(lon - Number(meta.lon)) <= placeCoordTol
    }
    readonly property bool terrainMatchesPlace: {
        if (!hasTerrain) return false
        const t = projectTerrain
        if (t.lat === undefined || t.lon === undefined) return true
        const lat = Number(latField.text)
        const lon = Number(lonField.text)
        return Math.abs(lat - Number(t.lat)) <= placeCoordTol
               && Math.abs(lon - Number(t.lon)) <= placeCoordTol
    }
    readonly property string weatherStatusText: {
        if (Weather.busy || Pvgis.busy)
            return Weather.status || Pvgis.status
        if (hasWeather && weatherMatchesPlace) {
            const src = projectWeatherMeta.source || "?"
            return "Météo " + src + " enregistrée dans le projet"
        }
        if (hasWeather && !weatherMatchesPlace)
            return "Lieu modifié — réimportez Open-Meteo ou PVGIS"
        if (Weather.status || Pvgis.status)
            return Weather.status || Pvgis.status
        return "Aucune météo — importez Open-Meteo ou PVGIS"
    }
    readonly property string terrainStatusText: {
        if (Terrain.busy)
            return Terrain.status || "Relief…"
        if (hasTerrain && terrainMatchesPlace) {
            const t = projectTerrain
            return "Pente enregistrée : " + (t.tilt !== undefined ? t.tilt : "?")
                   + "° · az " + (t.azimuth !== undefined ? t.azimuth : "?") + "°"
                   + (t.elevation !== undefined ? (" · alt " + Math.round(t.elevation) + " m") : "")
        }
        if (hasTerrain && !terrainMatchesPlace)
            return "Lieu modifié — réestimez la pente (DEM)"
        if (Terrain.status)
            return Terrain.status
        return "Estimez la pente terrain (Open-Meteo elevation)"
    }

    function loadFromProject() {
        locked = !!(Projects.currentProject.location
                    && Projects.currentProject.location.locked)
        const form = Projects.currentProject.formState || {}
        const loc = Projects.currentProject.location || {}
        syncingFields = true
        if (loc.name !== undefined)
            placeName.text = loc.name || ""
        if (loc.lat !== undefined)
            latField.text = String(loc.lat)
        if (loc.lon !== undefined)
            lonField.text = String(loc.lon)
        mapLat = Number(latField.text) || mapLat
        mapLon = Number(lonField.text) || mapLon
        terrainTilt.text = String(form.tilt !== undefined ? form.tilt : 30)
        terrainAz.text = String(form.azimuth !== undefined ? form.azimuth : 0)
        syncingFields = false
    }

    function coordsMoved(lat, lon, refLat, refLon) {
        if (refLat === undefined || refLon === undefined) return false
        return Math.abs(lat - Number(refLat)) > placeCoordTol
               || Math.abs(lon - Number(refLon)) > placeCoordTol
    }

    function weatherStaleFor(lat, lon) {
        if (!hasWeather) return false
        const meta = projectWeatherMeta
        if (meta.lat === undefined || meta.lon === undefined) return false
        return coordsMoved(lat, lon, meta.lat, meta.lon)
    }

    function terrainStaleFor(lat, lon) {
        if (!hasTerrain) return false
        const t = projectTerrain
        if (t.lat === undefined || t.lon === undefined) return false
        return coordsMoved(lat, lon, t.lat, t.lon)
    }

    function saveLocation() {
        const lat = Number(latField.text)
        const lon = Number(lonField.text)
        const patch = {
            location: {
                name: placeName.text,
                lat: lat,
                lon: lon,
                locked: root.locked
            }
        }
        const meta = projectWeatherMeta
        if (hasWeather && (meta.lat === undefined || meta.lon === undefined)) {
            patch.weatherMeta = Object.assign({}, meta, {
                lat: lat,
                lon: lon,
                source: meta.source || "imported"
            })
        } else if (weatherStaleFor(lat, lon)) {
            patch.weatherData = []
            patch.weatherMeta = {}
        }
        const terr = projectTerrain
        if (hasTerrain && (terr.lat === undefined || terr.lon === undefined)) {
            patch.terrain = Object.assign({}, terr, {
                lat: lat,
                lon: lon,
                ok: true,
                source: terr.source || "open-meteo-dem"
            })
        } else if (terrainStaleFor(lat, lon)) {
            patch.terrain = {}
        }
        Projects.updateCurrent(patch)
    }

    function setValidated(v) {
        if (v) {
            startValidation()
        } else {
            root.locked = false
            saveLocation()
            AppController.toast("Modification du lieu")
        }
    }

    function startValidation() {
        if (LocationPipeline.busy) return
        saveLocation()
        root.locked = true
        const form = Projects.currentProject.formState || {}
        const peak = Number(form.Ppeak)
            || Number(((Projects.currentProject.sizingResult || {}).best || {}).Ppeak)
            || 3
        const tilt = Number(terrainTilt.text) || Number(form.tilt) || 30
        const az = Number(terrainAz.text) || Number(form.azimuth) || 0
        LocationPipeline.start(Number(latField.text), Number(lonField.text),
                               tilt, az, peak, 14)
        AppController.toast("Validation du lieu — imports en cours…")
    }

    Component.onCompleted: loadFromProject()
    Connections {
        target: Projects
        function onCurrentChanged() { root.loadFromProject() }
    }

    readonly property var ghiValues: {
        const w = projectWeather
        let out = []
        for (let i = 0; i < w.length; ++i) out.push(w[i].GHI || 0)
        return out
    }
    readonly property var dhiValues: {
        const w = projectWeather
        let out = []
        for (let i = 0; i < w.length; ++i) out.push(w[i].DHI || 0)
        return out
    }
    readonly property var tempValues: {
        const w = projectWeather
        let out = []
        for (let i = 0; i < w.length; ++i) out.push(w[i].T_avg || 0)
        return out
    }
    readonly property real ghiAnnual: {
        let s = 0
        for (let i = 0; i < ghiValues.length; ++i) s += Number(ghiValues[i]) || 0
        return Math.round(s)
    }
    readonly property real tempAvg: {
        if (!tempValues.length) return 0
        let s = 0
        for (let i = 0; i < tempValues.length; ++i) s += Number(tempValues[i]) || 0
        return Math.round((s / tempValues.length) * 10) / 10
    }

    function applyMapToFields(lat, lon) {
        syncingFields = true
        mapLat = lat
        mapLon = lon
        latField.text = lat.toFixed(5)
        lonField.text = lon.toFixed(5)
        syncingFields = false
        saveLocation()
    }

    OseFormResults {
        Layout.fillWidth: true

        Popup {
            id: validationSplash
            parent: Overlay.overlay
            modal: true
            closePolicy: Popup.NoAutoClose
            anchors.centerIn: parent
            width: Math.min((Overlay.overlay ? Overlay.overlay.width : 800) - 48, 520)
            padding: 20
            visible: LocationPipeline.busy
            background: Rectangle {
                color: Theme.surface
                radius: Theme.radius * 2
                border.color: Theme.outline
            }
            contentItem: ColumnLayout {
                spacing: 12
                Label {
                    text: "Validation du lieu…"
                    font.pixelSize: 18
                    font.weight: Font.DemiBold
                    color: Theme.text
                    Layout.fillWidth: true
                }
                ProgressBar {
                    Layout.fillWidth: true
                    from: 0
                    to: 100
                    value: LocationPipeline.overallProgress
                    indeterminate: LocationPipeline.overallProgress <= 0
                }
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    font.pixelSize: 13
                    color: Theme.textDim
                    text: (LocationPipeline.stepName || "Import…")
                          + " — " + LocationPipeline.overallProgress + " %"
                }
                Repeater {
                    model: LocationPipeline.stepResults
                    delegate: RowLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        Label {
                            text: modelData.ok ? "✓" : "✗"
                            color: modelData.ok ? Theme.primary : Theme.warning
                            font.pixelSize: 14
                            font.bold: true
                        }
                        Label {
                            Layout.fillWidth: true
                            wrapMode: Text.WordWrap
                            font.pixelSize: 12
                            color: modelData.ok ? Theme.text : Theme.warning
                            text: modelData.name
                                  + (modelData.ok ? "" : (" — " + (modelData.message || "échec")))
                        }
                    }
                }
            }
        }

        OseCard {
            title: "Recherche"
            Flow {
                Layout.fillWidth: true
                spacing: 8
                TextField {
                    id: searchField
                    width: Ui.isPhone
                           ? Math.max(120, parent.width - (Geocode.busy ? 48 : 100))
                           : Math.max(160, parent.width - 120)
                    placeholderText: "Adresse (Nominatim)…"
                    enabled: !root.locked
                    onAccepted: { if (!root.locked) Geocode.search(text) }
                }
                OseBtn {
                    text: Geocode.busy ? "…" : (Ui.isPhone ? "OK" : "Chercher")
                    enabled: !Geocode.busy && !root.locked
                    onClicked: Geocode.search(searchField.text)
                }
            }
            Repeater {
                model: Geocode.results
                delegate: Button {
                    Layout.fillWidth: true
                    text: modelData.name
                    flat: true
                    onClicked: {
                        if (root.locked) return
                        placeName.text = modelData.name.split(",")[0]
                        root.applyMapToFields(modelData.lat, modelData.lon)
                        osmMap.setLocation(modelData.lat, modelData.lon, true)
                    }
                }
            }
        }

        OsmMapView {
            id: osmMap
            Layout.fillWidth: true
            Layout.preferredHeight: Ui.locationMapHeight
            interactive: !root.locked
            onLocationChanged: (lat, lon) => root.applyMapToFields(lat, lon)
            onZoomChangedByUser: (z) => { root.zoom = z }
            Component.onCompleted: {
                setLocation(root.mapLat, root.mapLon, true)
                zoom = root.zoom
            }
        }
        RowLayout {
            Layout.fillWidth: true
            OseBtn {
                text: "Plein écran"
                kind: "outline"
                onClicked: {
                    mapFs.latitude = osmMap.latitude
                    mapFs.longitude = osmMap.longitude
                    mapFs.viewLat = osmMap.viewLat
                    mapFs.viewLon = osmMap.viewLon
                    mapFs.zoom = osmMap.zoom
                    mapFs.mapLayer = osmMap.mapLayer
                    mapFullscreen.open()
                }
            }
            Item { Layout.fillWidth: true }
        }
        Dialog {
            id: mapFullscreen
            parent: Overlay.overlay
            modal: true
            anchors.centerIn: parent
            width: Overlay.overlay ? Overlay.overlay.width : 800
            height: Overlay.overlay ? Overlay.overlay.height : 600
            padding: 0
            title: ""
            standardButtons: Dialog.Close
            OsmMapView {
                id: mapFs
                anchors.fill: parent
                interactive: !root.locked
                onLocationChanged: (lat, lon) => {
                    osmMap.setLocation(lat, lon, false)
                    root.applyMapToFields(lat, lon)
                }
                onZoomChangedByUser: (z) => {
                    osmMap.zoom = z
                    root.zoom = z
                }
            }
        }
        Flow {
            Layout.fillWidth: true
            spacing: 8
            OseBtn {
                text: root.locked ? "Modifier" : (Ui.isPhone ? "Valider" : "Valider le lieu")
                kind: root.locked ? "outline" : "primary"
                enabled: !LocationPipeline.busy
                onClicked: root.setValidated(!root.locked)
            }
            OseBtn {
                text: LocationPipeline.busy ? "…" : "Réimporter"
                kind: "outline"
                visible: root.locked
                enabled: !LocationPipeline.busy
                onClicked: root.startValidation()
            }
        }
        GridLayout {
            columns: 2
            Layout.fillWidth: true
            columnSpacing: 12; rowSpacing: 8
            Label { text: "Nom" }
            TextField {
                id: placeName; Layout.fillWidth: true; enabled: !root.locked
                text: (Projects.currentProject.location || {}).name || ""
                onEditingFinished: root.saveLocation()
            }
            Label { text: "Latitude" }
            TextField {
                id: latField; Layout.fillWidth: true; enabled: !root.locked
                text: (Projects.currentProject.location || {}).lat !== undefined
                      ? String((Projects.currentProject.location || {}).lat) : "43.6045"
                onEditingFinished: {
                    if (root.syncingFields) return
                    mapLat = Number(text)
                    osmMap.setLocation(mapLat, Number(lonField.text), true)
                }
            }
            Label { text: "Longitude" }
            TextField {
                id: lonField; Layout.fillWidth: true; enabled: !root.locked
                text: (Projects.currentProject.location || {}).lon !== undefined
                      ? String((Projects.currentProject.location || {}).lon) : "1.444"
                onEditingFinished: {
                    if (root.syncingFields) return
                    mapLon = Number(text)
                    osmMap.setLocation(Number(latField.text), mapLon, true)
                }
            }
            Label { text: "Tilt toiture" }
            OseInputUnit {
                id: terrainTilt
                text: "30"
                unit: "°"; Layout.fillWidth: true
                onEditingFinished: {
                    if (root.syncingFields) return
                    const form = Projects.currentProject.formState || {}
                    Projects.updateCurrent({ formState: Object.assign({}, form, { tilt: Number(text) }) })
                }
            }
            Label { text: "Azimut" }
            OseInputUnit {
                id: terrainAz
                text: "0"
                unit: "°"; Layout.fillWidth: true
                onEditingFinished: {
                    if (root.syncingFields) return
                    const form = Projects.currentProject.formState || {}
                    Projects.updateCurrent({ formState: Object.assign({}, form, { azimuth: Number(text) }) })
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 6
            visible: !LocationPipeline.busy
                     && (LocationPipeline.stepResults && LocationPipeline.stepResults.length > 0)
            ProgressBar {
                Layout.fillWidth: true
                from: 0
                to: 100
                value: LocationPipeline.overallProgress
                indeterminate: LocationPipeline.busy && LocationPipeline.overallProgress <= 0
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 12
                color: Theme.textDim
                text: LocationPipeline.busy
                      ? ((LocationPipeline.stepName || "Import…")
                         + " — " + LocationPipeline.overallProgress + " %")
                      : "Import terminé"
            }
            Repeater {
                model: LocationPipeline.stepResults
                delegate: RowLayout {
                    Layout.fillWidth: true
                    spacing: 6
                    Label {
                        text: modelData.ok ? "✓" : "✗"
                        color: modelData.ok ? Theme.primary : Theme.warning
                        font.pixelSize: 14
                        font.bold: true
                    }
                    Label {
                        Layout.fillWidth: true
                        wrapMode: Text.WordWrap
                        font.pixelSize: 12
                        color: modelData.ok ? Theme.text : Theme.warning
                        text: modelData.name
                              + (modelData.ok ? "" : (" — " + (modelData.message || "échec")))
                    }
                }
            }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            visible: !!(Projects.currentProject.hourlyWeatherData
                        && (Projects.currentProject.hourlyWeatherData.nHours
                            || (Projects.currentProject.hourlyWeatherData.ghi || []).length))
            color: Theme.primary
            font.pixelSize: 12
            text: {
                const h = Projects.currentProject.hourlyWeatherData || {}
                const n = h.nHours || (h.ghi || []).length || 0
                if (!n) return ""
                return "TMY horaire : " + (h.source || "?") + " · " + n + " h · année "
                       + (h.year || "?") + " · GHI ≈ " + (h.annualGhiKwh || "?") + " kWh/m²"
            }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            visible: !!(Projects.currentProject.pvgisPvcalc
                         && Projects.currentProject.pvgisPvcalc.ok)
            color: Theme.text
            font.pixelSize: 13
            text: {
                const p = Projects.currentProject.pvgisPvcalc || {}
                if (!p.ok) return ""
                const ours = (Projects.currentProject.gridResult || {}).E_annual
                    || ((Projects.currentProject.sizingResult || {}).best || {}).E_annual
                    || 0
                let s = "PVcalc " + Math.round(p.E_y) + " kWh/an"
                    + " · " + (p.peakpower || "?") + " kWc"
                    + " · tilt " + (p.tilt || 0) + "°"
                if (ours > 0) {
                    const d = ((ours - p.E_y) / p.E_y) * 100
                    s += " · OSE " + Math.round(ours) + " kWh/an ("
                         + (d >= 0 ? "+" : "") + d.toFixed(1) + " %)"
                }
                return s
            }
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            visible: !!(Projects.currentProject.weatherCrossCheck
                         && (Projects.currentProject.weatherCrossCheck.openMeteoAnnualKwh
                             || Projects.currentProject.weatherCrossCheck.pvgisAnnualKwh))
            color: (Projects.currentProject.weatherCrossCheck
                    && Projects.currentProject.weatherCrossCheck.ok) ? Theme.textDim : Theme.warning
            font.pixelSize: 12
            text: {
                const c = Projects.currentProject.weatherCrossCheck || {}
                let s = "Cohérence météo : Open-Meteo "
                        + (c.openMeteoAnnualKwh !== undefined ? c.openMeteoAnnualKwh : "?")
                        + " kWh/m² · PVGIS "
                        + (c.pvgisAnnualKwh !== undefined ? c.pvgisAnnualKwh : "?")
                        + " kWh/m² · TMY "
                        + (c.hourlyAnnualKwh !== undefined ? c.hourlyAnnualKwh : "?")
                        + " kWh/m²"
                if (c.maxDeltaPct !== undefined)
                    s += " · écart max " + c.maxDeltaPct + " %"
                if (c.warnings && c.warnings.length)
                    s += " ⚠ " + c.warnings.join(" ; ")
                return s
            }
        }
        Connections {
            target: LocationPipeline
            function onFinished(ok, results) {
                const r = results || {}
                const patch = {}
                if (r.weatherData !== undefined) patch.weatherData = r.weatherData
                if (r.weatherMeta !== undefined) patch.weatherMeta = r.weatherMeta
                if (r.hourlyWeatherData !== undefined) patch.hourlyWeatherData = r.hourlyWeatherData
                if (r.pvgisWeatherData !== undefined) patch.pvgisWeatherData = r.pvgisWeatherData
                if (r.pvgisWeatherMeta !== undefined) patch.pvgisWeatherMeta = r.pvgisWeatherMeta
                if (r.pvgisPvcalc !== undefined) patch.pvgisPvcalc = r.pvgisPvcalc
                if (r.weatherCrossCheck !== undefined) patch.weatherCrossCheck = r.weatherCrossCheck

                const form = Object.assign({}, Projects.currentProject.formState || {})
                if (r.terrain !== undefined) {
                    const t = r.terrain
                    if (t.tilt !== undefined) { terrainTilt.text = String(t.tilt); form.tilt = t.tilt }
                    if (t.azimuth !== undefined) { terrainAz.text = String(t.azimuth); form.azimuth = t.azimuth }
                    if (t.elevation !== undefined) form.terrainElev = t.elevation
                    patch.terrain = Object.assign({}, t, {
                        lat: Number(latField.text), lon: Number(lonField.text),
                        ok: true, source: "open-meteo-dem"
                    })
                }
                form.energyMode = "study"
                patch.formState = form

                const loc = Object.assign({}, Projects.currentProject.location || {}, { locked: ok })
                if (r.pvgisPvcalc && r.pvgisPvcalc.ok) {
                    const elev = Number(r.pvgisPvcalc.elevation) || 0
                    if (elev > 0) loc.alt = elev
                }
                patch.location = loc
                root.locked = ok
                Projects.updateCurrent(patch)

                if (ok)
                    AppController.toast("Lieu validé — données importées et enregistrées")
                else
                    AppController.toast("Validation partielle — voir les étapes en échec", 5000)
            }
        }
        Connections {
            target: Geocode
            function onFinished(ok) {
                if (ok && Geocode.results.length > 0 && placeName.text.length === 0)
                    placeName.text = Geocode.results[0].name.split(",")[0]
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: root.weatherStatusText
            color: root.weatherMatchesPlace ? Theme.textDim : Theme.warning
        }

        results: ColumnLayout {
            spacing: 10

            Flow {
                Layout.fillWidth: true
                spacing: 8
                visible: root.hasWeather && root.weatherMatchesPlace
                KpiCard {
                    title: "GHI annuel"
                    value: root.ghiAnnual + " kWh/m²"
                    subtitle: (projectWeatherMeta.source || "météo")
                }
                KpiCard {
                    title: "T° moyenne"
                    value: root.tempAvg + " °C"
                }
                KpiCard {
                    title: "Pente DEM"
                    value: root.terrainMatchesPlace && projectTerrain.tilt !== undefined
                           ? (projectTerrain.tilt + " °") : "—"
                    subtitle: root.terrainMatchesPlace && projectTerrain.elevation !== undefined
                              ? (Math.round(projectTerrain.elevation) + " m")
                              : "à estimer"
                }
                KpiCard {
                    title: "Azimut terrain"
                    value: root.terrainMatchesPlace && projectTerrain.azimuth !== undefined
                           ? (projectTerrain.azimuth + " °") : "—"
                }
            }

            OseCard {
                title: "Irradiation globale (GHI)"
                visible: root.hasWeather && root.weatherMatchesPlace
                SimpleBarChart {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 170
                    unit: "kWh/m²"
                    decimals: 0
                    values: root.ghiValues
                }
            }
            OseCard {
                title: "Irradiation diffuse (DHI)"
                visible: root.hasWeather && root.weatherMatchesPlace
                SimpleBarChart {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 160
                    unit: "kWh/m²"
                    decimals: 0
                    barColor: Theme.accent
                    values: root.dhiValues
                }
            }
            OseCard {
                title: "Température moyenne"
                visible: root.hasWeather && root.weatherMatchesPlace
                SimpleBarChart {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 160
                    unit: "°C"
                    decimals: 1
                    barColor: Theme.warning
                    values: root.tempValues
                }
            }
            OseCard {
                title: "Relief du site"
                visible: root.terrainMatchesPlace
                hint: "Estimé via Open-Meteo elevation, lié au lieu validé."
                GridLayout {
                    columns: 2
                    Layout.fillWidth: true
                    columnSpacing: 12
                    rowSpacing: 6
                    Label { text: "Pente"; color: Theme.textDim }
                    Label {
                        text: (projectTerrain.tilt !== undefined ? projectTerrain.tilt : "—") + " °"
                        font.weight: Font.DemiBold
                        color: Theme.text
                    }
                    Label { text: "Azimut pente"; color: Theme.textDim }
                    Label {
                        text: (projectTerrain.azimuth !== undefined ? projectTerrain.azimuth : "—") + " °"
                        font.weight: Font.DemiBold
                        color: Theme.text
                    }
                    Label { text: "Altitude"; color: Theme.textDim }
                    Label {
                        text: projectTerrain.elevation !== undefined
                              ? (Math.round(projectTerrain.elevation) + " m") : "—"
                        font.weight: Font.DemiBold
                        color: Theme.text
                    }
                }
            }
            OseAlert {
                visible: !root.weatherMatchesPlace
                kind: "warning"
                text: root.hasWeather
                      ? "Lieu modifié — réimportez Open-Meteo ou PVGIS."
                      : "Aucune météo — importez Open-Meteo ou PVGIS pour afficher les graphiques."
            }
            OseAlert {
                visible: root.weatherMatchesPlace && !root.terrainMatchesPlace
                kind: "warning"
                text: "Estimez la pente (DEM) pour compléter le profil du site."
            }
        }
    }
}
