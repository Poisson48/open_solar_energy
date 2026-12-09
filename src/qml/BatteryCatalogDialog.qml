import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import OpenSolarEnergy
import "controls"

/** Catalogue batteries embarqué (EVShop TTC + rack 48 V/51,2 V prix entreprise HT) — lecture seule. */
Dialog {
    id: root
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    focus: true
    padding: 0
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    width: Math.min((parent ? parent.width : 1100) - (Ui.isPhone ? 16 : 48), 1120)
    height: Math.min((parent ? parent.height : 760) - (Ui.isPhone ? 24 : 48), 780)

    property string search: ""
    property string selectedId: ""
    property string sortKey: "eur_per_kwh"
    property bool sortAsc: true
    property string sourceFilter: ""

    readonly property var sortOptions: [
        { label: "€/kWh", value: "eur_per_kwh" },
        { label: "Prix", value: "price_eur" },
        { label: "Capacité kWh", value: "energy_kwh" },
        { label: "Tension", value: "voltage_nominal_v" },
        { label: "Marque", value: "brand" },
        { label: "Famille", value: "family" },
        { label: "Source", value: "source" },
        { label: "Stock", value: "stock_qty" }
    ]
    readonly property var sourceOptions: [
        { label: "Toutes sources", value: "" },
        { label: "EVShop", value: "evshop" },
        { label: "Rack 48 V", value: "rack" }
    ]
    readonly property var rawResults: filterSource(Catalog.searchBatteries(search))
    readonly property var results: sortItems(rawResults)
    readonly property var selected: selectedId.length > 0 ? Catalog.getBattery(selectedId) : ({})

    function filterSource(items) {
        if (!items)
            return []
        if (!sourceFilter)
            return items
        const out = []
        for (let i = 0; i < items.length; ++i) {
            if (items[i].source === sourceFilter)
                out.push(items[i])
        }
        return out
    }

    function money(v) {
        if (v === undefined || v === null || v === "" || isNaN(Number(v)))
            return ""
        return (Math.round(Number(v) * 100) / 100) + " €"
    }

    function priceLine(item) {
        if (!item)
            return ""
        const price = item.price_eur
            ? money(item.price_eur) + " " + (item.price_type === "TTC" ? "TTC" : "HT")
            : "Prix pro sur devis"
        const perKwh = item.eur_per_kwh ? " · " + item.eur_per_kwh + " €/kWh" : ""
        const stock = item.stock_status && item.stock_status !== "sur devis"
            ? " · " + item.stock_status : ""
        return price + perKwh + stock
    }

    function isRack(item) {
        return !!item && item.source === "rack"
    }

    function sourceLabel(item) {
        if (!item)
            return ""
        return item.source === "rack"
            ? "Catalogue rack 19\" / empilable — prix entreprise HT"
            : "Catalogue EVShop — prix TTC"
    }

    function rackDim(item) {
        if (!item)
            return "—"
        return (item.width_mm || "?") + " × " + (item.depth_mm || "?") + " × "
             + (item.height_mm || "?") + " mm"
    }

    function sourcingText(item) {
        if (!item || !item.sourcing)
            return "Aucune offre relevée à ce jour — à sourcer chez Rexel en priorité (compte professionnel requis)."
        const out = []
        if (item.sourcing.note_rexel)
            out.push("• Rexel — " + item.sourcing.note_rexel)
        const offers = item.sourcing.offres ? item.sourcing.offres : []
        for (let i = 0; i < offers.length; ++i) {
            const offer = offers[i]
            const price = offer.prix_eur
                ? money(offer.prix_eur) + " " + (offer.type_prix || "")
                : "Sur devis"
            const dispo = offer.disponibilite ? " · " + offer.disponibilite : ""
            const note = offer.note ? "\n   " + offer.note : ""
            out.push("• " + (offer.fournisseur || "?") + " — " + price + dispo + note)
        }
        if (item.sourcing.note)
            out.push("Synthèse : " + item.sourcing.note)
        return out.join("\n")
    }

    function sortValue(item, key) {
        return item ? item[key] : undefined
    }

    function sortItems(items) {
        if (!items || items.length === 0)
            return []
        const numeric = ["eur_per_kwh", "price_eur", "energy_kwh", "voltage_nominal_v", "stock_qty"].indexOf(sortKey) >= 0
        const arr = []
        for (let i = 0; i < items.length; ++i)
            arr.push(items[i])
        arr.sort(function(a, b) {
            let va = sortValue(a, sortKey)
            let vb = sortValue(b, sortKey)
            if (numeric) {
                va = Number(va)
                vb = Number(vb)
                if (isNaN(va)) va = 1e9
                if (isNaN(vb)) vb = 1e9
            } else {
                va = String(va || "").toLowerCase()
                vb = String(vb || "").toLowerCase()
            }
            if (va < vb) return sortAsc ? -1 : 1
            if (va > vb) return sortAsc ? 1 : -1
            const sa = String(a.name || "").toLowerCase()
            const sb = String(b.name || "").toLowerCase()
            return sa < sb ? -1 : (sa > sb ? 1 : 0)
        })
        return arr
    }

    function ensureSelection() {
        if (results.length === 0) {
            selectedId = ""
            return
        }
        for (let i = 0; i < results.length; ++i) {
            if (results[i].id === selectedId)
                return
        }
        selectedId = results[0].id
    }

    function notesText(item) {
        const n = item && item.notes ? item.notes : []
        if (!n || n.length === 0)
            return "—"
        const parts = []
        for (let i = 0; i < n.length; ++i)
            parts.push(String(n[i]))
        return "• " + parts.join("\n• ")
    }

    function applyBattery() {
        const b = root.selected
        if (!b || !b.id)
            return
        const f = Projects.currentProject.formState || {}
        const chem = (b.chemistry || "").toUpperCase()
        const tech = chem.indexOf("LFP") >= 0 ? "LFP"
                   : (chem.indexOf("NMC") >= 0 ? "NMC" : (f.battTech || "NMC"))
        Projects.updateCurrent({
            formState: Object.assign({}, f, {
                batteryId: b.id,
                batteryModel: b.name || b.id,
                battKwh: b.energy_kwh || f.battKwh || 5,
                battTech: tech,
                offgridResult: {},
                battDod: f.battDod !== undefined ? f.battDod : (b.dod_pct || 80)
            })
        })
        AppController.toast("Batterie appliquée au projet", 3000)
        AppController.autoSave("Batterie — " + (b.name || b.id))
    }

    function sections(item) {
        if (!item || !item.id)
            return []
        const out = []
        if (item.source === "rack") {
            out.push({ title: "Achat — prix entreprise", text: sourcingText(item) })
            out.push({ title: "Tension de charge / coupure (doc §2.1)", text: item.charger || "—" })
        } else {
            out.push({ title: "Chargeur", text: item.charger || "—" })
        }
        out.push({ title: "Onduleur / chargeur", text: item.inverter || "—" })
        out.push({ title: "BMS", text: item.bms_recommendation || "—" })
        out.push({ title: "Protection / busbar", text: item.protection || "—" })
        out.push({ title: "Verdict", text: item.verdict || "—" })
        if (item.battery_emulator)
            out.push({ title: "Battery-Emulator", text: item.battery_emulator })
        return out
    }

    onOpened: {
        search = ""
        searchField.text = ""
        sortKey = "eur_per_kwh"
        sortAsc = true
        sourceFilter = ""
        if (batterySortBox)
            batterySortBox.currentIndex = 0
        if (sourceBox)
            sourceBox.currentIndex = 0
        ensureSelection()
    }
    onResultsChanged: ensureSelection()

    background: Rectangle {
        color: Theme.surface
        radius: Theme.radius * 2
        border.color: Theme.outline
    }

    header: null
    footer: null

    contentItem: ColumnLayout {
        spacing: 0
        width: root.availableWidth
        height: root.availableHeight

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spaceLg
            Layout.rightMargin: Theme.spaceMd
            Layout.topMargin: Theme.spaceLg
            Layout.bottomMargin: Theme.spaceSm
            spacing: Theme.spaceSm

            Label {
                Layout.fillWidth: true
                text: "Catalogue batteries"
                color: Theme.text
                font.pixelSize: 18
                font.weight: Font.DemiBold
            }
            Label {
                text: Catalog.catalogBatteryCount + " références · EVShop + rack"
                color: Theme.textDim
                font.pixelSize: Theme.fontSizeCaption
            }
            OseBtn {
                text: "Fermer"
                kind: "flat"
                implicitHeight: Theme.controlHeightMd
                onClicked: root.close()
            }
        }

        Label {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spaceLg
            Layout.rightMargin: Theme.spaceLg
            Layout.bottomMargin: Theme.spaceSm
            text: "Prix TTC EVShop et prix entreprise HT rack, stock indicatif. Vérifier la tension et la configuration sur l'étiquette du pack avant achat."
            color: Theme.textDim
            font.pixelSize: Theme.fontSizeCaption
            wrapMode: Text.WordWrap
        }

        OseTextField {
            id: searchField
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spaceLg
            Layout.rightMargin: Theme.spaceLg
            Layout.bottomMargin: Theme.spaceXs
            hint: "Rechercher (marque, 48 V, rack, Pylontech, 10 kWh, Rexel…)"
            onTextChanged: root.search = text
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.spaceLg
            Layout.rightMargin: Theme.spaceLg
            Layout.bottomMargin: Theme.spaceSm
            spacing: Theme.spaceXs
            Label {
                text: "Source"
                color: Theme.textDim
                font.pixelSize: Theme.fontSizeCaption
            }
            ComboBox {
                id: sourceBox
                Layout.preferredWidth: Ui.isPhone ? 108 : 148
                implicitHeight: 32
                model: root.sourceOptions
                textRole: "label"
                valueRole: "value"
                onActivated: root.sourceFilter = currentValue
            }
            Label {
                text: "Trier"
                color: Theme.textDim
                font.pixelSize: Theme.fontSizeCaption
            }
            ComboBox {
                id: batterySortBox
                Layout.fillWidth: true
                implicitHeight: 32
                model: root.sortOptions
                textRole: "label"
                valueRole: "value"
                onActivated: {
                    root.sortKey = currentValue
                    root.sortAsc = ["brand", "family", "source"].indexOf(currentValue) >= 0
                }
            }
            OseBtn {
                text: root.sortAsc ? "↑" : "↓"
                kind: "outline"
                implicitHeight: 32
                leftPadding: 8
                rightPadding: 8
                ToolTip.visible: hovered
                ToolTip.text: root.sortAsc ? "Croissant" : "Décroissant"
                onClicked: root.sortAsc = !root.sortAsc
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: Theme.spaceLg
            Layout.rightMargin: Theme.spaceLg
            Layout.bottomMargin: Theme.spaceLg
            spacing: Theme.spaceMd

            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: Ui.isPhone ? Math.max(132, root.width * 0.38) : Math.max(280, root.width * 0.34)
                color: Theme.surface
                radius: Theme.radius
                border.color: Theme.outline

                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 1
                    spacing: 0

                    ListView {
                        id: list
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        clip: true
                        model: root.results
                        spacing: 0
                        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                        delegate: Item {
                            width: ListView.view.width
                            height: 70

                            Rectangle {
                                anchors.fill: parent
                                color: root.selectedId === modelData.id ? Theme.primarySubtle : "transparent"
                            }
                            Rectangle {
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.bottom: parent.bottom
                                height: 1
                                color: Theme.outline
                            }

                            ColumnLayout {
                                anchors.fill: parent
                                anchors.leftMargin: Theme.spaceSm
                                anchors.rightMargin: Theme.spaceSm
                                anchors.topMargin: 6
                                anchors.bottomMargin: 6
                                spacing: 1

                                Label {
                                    Layout.fillWidth: true
                                    text: modelData.name || ""
                                    color: Theme.text
                                    font.pixelSize: Theme.fontSizeBody
                                    font.weight: Font.DemiBold
                                    elide: Text.ElideRight
                                    maximumLineCount: 2
                                    wrapMode: Text.WordWrap
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: (modelData.family || "") + " · "
                                          + (modelData.energy_kwh || "?") + " kWh · "
                                          + (modelData.voltage_nominal_v || "?") + " V"
                                    color: Theme.textDim
                                    font.pixelSize: Theme.fontSizeCaption
                                    elide: Text.ElideRight
                                }
                                Label {
                                    Layout.fillWidth: true
                                    text: (modelData.source === "rack" ? "Rack · " : "")
                                          + root.priceLine(modelData)
                                    color: Theme.textDim
                                    font.pixelSize: Theme.fontSizeCaption
                                    elide: Text.ElideRight
                                }
                            }

                            MouseArea {
                                anchors.fill: parent
                                onClicked: root.selectedId = modelData.id
                            }
                        }

                        Label {
                            anchors.centerIn: parent
                            visible: list.count === 0
                            text: "Aucun résultat."
                            color: Theme.textDim
                        }
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: Theme.surface
                radius: Theme.radius
                border.color: Theme.outline

                Flickable {
                    anchors.fill: parent
                    anchors.margins: Theme.spaceMd
                    clip: true
                    contentWidth: width
                    contentHeight: detail.implicitHeight
                    ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }

                    Column {
                        id: detail
                        width: parent.width
                        spacing: Theme.spaceSm

                        Label {
                            width: parent.width
                            visible: !root.selected || !root.selected.id
                            text: "Sélectionnez une batterie."
                            color: Theme.textDim
                            font.pixelSize: Theme.fontSizeBody
                            wrapMode: Text.WordWrap
                        }

                        Label {
                            width: parent.width
                            visible: root.selected && !!root.selected.id
                            text: root.selected.name || ""
                            color: Theme.text
                            font.pixelSize: Theme.fontSizeCardTitle
                            font.weight: Font.DemiBold
                            wrapMode: Text.WordWrap
                        }

                        Label {
                            width: parent.width
                            visible: root.selected && !!root.selected.id
                            text: (root.selected.brand || "") + " · "
                                  + (root.selected.family || "") + " · "
                                  + (root.selected.form || "")
                            color: Theme.textDim
                            font.pixelSize: Theme.fontSizeCaption
                            wrapMode: Text.WordWrap
                        }

                        Label {
                            width: parent.width
                            visible: root.selected && !!root.selected.id
                            text: root.sourceLabel(root.selected)
                            color: Theme.textDim
                            font.pixelSize: Theme.fontSizeCaption
                            font.italic: true
                            wrapMode: Text.WordWrap
                        }

                        Label {
                            width: parent.width
                            visible: root.selected && !!root.selected.id
                            text: root.priceLine(root.selected) + " · "
                                  + (root.selected.energy_kwh || "?") + " kWh"
                            color: root.selected && root.selected.price_eur ? Theme.primary : Theme.textDim
                            font.pixelSize: Theme.fontSizeBody
                            font.weight: Font.DemiBold
                            wrapMode: Text.WordWrap
                        }

                        GridLayout {
                            width: parent.width
                            visible: root.selected && !!root.selected.id
                            columns: 2
                            columnSpacing: Theme.spaceSm
                            rowSpacing: 4

                            Label { text: "Tension"; color: Theme.textDim; font.pixelSize: Theme.fontSizeCaption }
                            Label {
                                Layout.fillWidth: true
                                text: (root.selected.voltage_nominal_v || "—") + " V"
                                      + (root.selected.voltage_min_v && root.selected.voltage_max_v
                                         ? " (" + root.selected.voltage_min_v + "–" + root.selected.voltage_max_v + " V)"
                                         : "")
                                color: Theme.text
                                font.pixelSize: Theme.fontSizeCaption
                                wrapMode: Text.WordWrap
                            }
                            Label { text: "Configuration"; color: Theme.textDim; font.pixelSize: Theme.fontSizeCaption; visible: !root.isRack(root.selected) }
                            Label {
                                Layout.fillWidth: true
                                text: root.selected.configuration || "—"
                                color: Theme.text
                                font.pixelSize: Theme.fontSizeCaption
                                wrapMode: Text.WordWrap
                                visible: !root.isRack(root.selected)
                            }
                            Label { text: "Capacité"; color: Theme.textDim; font.pixelSize: Theme.fontSizeCaption }
                            Label {
                                Layout.fillWidth: true
                                text: (root.selected.capacity_ah || "—") + " Ah"
                                color: Theme.text
                                font.pixelSize: Theme.fontSizeCaption
                            }
                            Label { text: "Masse"; color: Theme.textDim; font.pixelSize: Theme.fontSizeCaption }
                            Label {
                                Layout.fillWidth: true
                                text: (root.selected.mass_kg || "—") + " kg"
                                color: Theme.text
                                font.pixelSize: Theme.fontSizeCaption
                            }
                            Label { text: "Chimie"; color: Theme.textDim; font.pixelSize: Theme.fontSizeCaption }
                            Label {
                                Layout.fillWidth: true
                                text: root.selected.chemistry || "—"
                                color: Theme.text
                                font.pixelSize: Theme.fontSizeCaption
                            }
                            Label { text: "Démontable"; color: Theme.textDim; font.pixelSize: Theme.fontSizeCaption; visible: !root.isRack(root.selected) }
                            Label {
                                Layout.fillWidth: true
                                text: root.selected.removable || "—"
                                color: Theme.text
                                font.pixelSize: Theme.fontSizeCaption
                                visible: !root.isRack(root.selected)
                            }

                            // Champs spécifiques au catalogue rack 19" / empilable
                            Label {
                                visible: root.isRack(root.selected)
                                text: "Topologie"
                                color: Theme.textDim
                                font.pixelSize: Theme.fontSizeCaption
                            }
                            Label {
                                visible: root.isRack(root.selected)
                                Layout.fillWidth: true
                                text: (root.selected.topology || "—")
                                      + (root.selected.bus_protocols_label
                                         ? " · " + root.selected.bus_protocols_label : "")
                                color: Theme.text
                                font.pixelSize: Theme.fontSizeCaption
                                wrapMode: Text.WordWrap
                            }
                            Label {
                                visible: root.isRack(root.selected)
                                text: "DOD / utile"
                                color: Theme.textDim
                                font.pixelSize: Theme.fontSizeCaption
                            }
                            Label {
                                visible: root.isRack(root.selected)
                                Layout.fillWidth: true
                                text: (root.selected.dod_pct || "—") + " % · "
                                      + (root.selected.energy_usable_kwh || "—") + " kWh utiles"
                                color: Theme.text
                                font.pixelSize: Theme.fontSizeCaption
                                wrapMode: Text.WordWrap
                            }
                            Label {
                                visible: root.isRack(root.selected)
                                text: "Courants"
                                color: Theme.textDim
                                font.pixelSize: Theme.fontSizeCaption
                            }
                            Label {
                                visible: root.isRack(root.selected)
                                Layout.fillWidth: true
                                text: "charge " + (root.selected.charge_current_max_a || "—") + " A · décharge "
                                      + (root.selected.discharge_current_max_a || "—") + " A · crête "
                                      + (root.selected.peak_current_a || "—") + " A"
                                color: Theme.text
                                font.pixelSize: Theme.fontSizeCaption
                                wrapMode: Text.WordWrap
                            }
                            Label {
                                visible: root.isRack(root.selected)
                                text: "Dimensions"
                                color: Theme.textDim
                                font.pixelSize: Theme.fontSizeCaption
                            }
                            Label {
                                visible: root.isRack(root.selected)
                                Layout.fillWidth: true
                                text: root.rackDim(root.selected)
                                      + (root.selected.rack_u ? " · " + root.selected.rack_u + " U" : "")
                                color: Theme.text
                                font.pixelSize: Theme.fontSizeCaption
                                wrapMode: Text.WordWrap
                            }
                            Label {
                                visible: root.isRack(root.selected)
                                text: "Baie mini"
                                color: Theme.textDim
                                font.pixelSize: Theme.fontSizeCaption
                            }
                            Label {
                                visible: root.isRack(root.selected)
                                Layout.fillWidth: true
                                text: (root.selected.bay_depth_min_mm || "—") + " mm"
                                      + (root.selected.depth_mm > 500 ? " → baie 800 mm" : "")
                                color: Theme.text
                                font.pixelSize: Theme.fontSizeCaption
                                wrapMode: Text.WordWrap
                            }
                            Label {
                                visible: root.isRack(root.selected)
                                text: "Victron"
                                color: Theme.textDim
                                font.pixelSize: Theme.fontSizeCaption
                            }
                            Label {
                                visible: root.isRack(root.selected)
                                Layout.fillWidth: true
                                text: (root.selected.victron_compat || "—")
                                      + (root.selected.victron_cable
                                         ? " · " + root.selected.victron_cable : "")
                                color: Theme.text
                                font.pixelSize: Theme.fontSizeCaption
                                wrapMode: Text.WordWrap
                            }
                            Label {
                                visible: root.isRack(root.selected)
                                text: "Modules min 5 kVA"
                                color: Theme.textDim
                                font.pixelSize: Theme.fontSizeCaption
                            }
                            Label {
                                visible: root.isRack(root.selected)
                                Layout.fillWidth: true
                                text: (root.selected.modules_min_5kva || "—")
                                      + " · max " + (root.selected.max_parallel || "—") + " en parallèle"
                                color: Theme.text
                                font.pixelSize: Theme.fontSizeCaption
                                wrapMode: Text.WordWrap
                            }
                        }

                        Repeater {
                            model: root.sections(root.selected)
                            delegate: Column {
                                width: detail.width
                                spacing: 2
                                Label {
                                    text: modelData.title
                                    color: Theme.text
                                    font.pixelSize: Theme.fontSizeBody
                                    font.weight: Font.DemiBold
                                }
                                Label {
                                    width: parent.width
                                    text: modelData.text
                                    color: Theme.textDim
                                    font.pixelSize: Theme.fontSizeCaption
                                    wrapMode: Text.WordWrap
                                }
                            }
                        }

                        Column {
                            width: parent.width
                            spacing: 2
                            visible: root.selected && !!root.selected.id
                            Label {
                                text: "Notes"
                                color: Theme.text
                                font.pixelSize: Theme.fontSizeBody
                                font.weight: Font.DemiBold
                            }
                            Label {
                                width: parent.width
                                text: root.notesText(root.selected)
                                color: Theme.textDim
                                font.pixelSize: Theme.fontSizeCaption
                                wrapMode: Text.WordWrap
                            }
                        }

                        RowLayout {
                            width: parent.width
                            spacing: Theme.spaceSm
                            OseBtn {
                                visible: root.selected && !!root.selected.id
                                text: "Utiliser cette batterie"
                                kind: "primary"
                                onClicked: root.applyBattery()
                            }
                            OseBtn {
                                visible: root.selected && !!root.selected.url
                                text: root.isRack(root.selected)
                                      ? "Ouvrir la fiche fournisseur"
                                      : "Ouvrir la fiche EVShop"
                                kind: "outline"
                                onClicked: Qt.openUrlExternally(root.selected.url)
                            }
                        }
                    }
                }
            }
        }
    }
}
