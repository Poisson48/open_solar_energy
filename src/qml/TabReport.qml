import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "controls"

OseTabPage {
    id: root
    title: "Rapport"
    subtitle: "Rapport d'étude PV (structure type PV*SOL) : technique, énergie, économie."

    property var meta: ({})
    readonly property var diagnosis: AppController.resultsDiagnosis

    function clientValue(client, key, legacyKey) {
        if (client[key] !== undefined && client[key] !== null)
            return client[key]
        if (legacyKey && client[legacyKey] !== undefined && client[legacyKey] !== null)
            return client[legacyKey]
        return ""
    }

    function staleMessage(d) {
        const changes = d.changes && d.changes.length ? d.changes.join(", ") : "paramètres modifiés"
        return "Export PDF bloqué : résultats périmés (" + changes
                + "). Recalculez les résultats concernés dans leurs onglets avant l'export."
    }

    function refresh() {
        const project = Projects.currentProject || {}
        const loc = project.location || {}
        const form = project.formState || {}
        const best = (project.sizingResult || {}).best || {}
        const client = project.client || ""
        meta = { client: typeof client === "string" ? client : (client.name || ""),
                 location: loc.name || "", Ppeak: form.Ppeak !== undefined ? form.Ppeak : (best.Ppeak || 0),
                 tilt: form.tilt !== undefined ? form.tilt : 30,
                 azimuth: form.azimuth !== undefined ? form.azimuth : 0,
                 installType: project.installType || "" }
        const c = Projects.clientObject()
        clientName.text = c.name || c.nom || meta.client || ""
        clientEmail.text = c.email || ""
        clientPhone.text = clientValue(c, "phone", "tel")
        clientAddr.text = clientValue(c, "address", "adresse")
        clientZip.text = clientValue(c, "zip", "cp")
        clientCity.text = clientValue(c, "city")
    }

    function persistClient() {
        const original = Projects.clientObject()
        const client = {}
        for (const key in original)
            client[key] = original[key]
        client.name = clientName.text
        client.email = clientEmail.text
        client.phone = clientPhone.text
        client.address = clientAddr.text
        client.zip = clientZip.text
        client.city = clientCity.text
        Projects.setClientObject(client)
    }

    function exportReport(openPreview) {
        const project = Projects.currentProject || {}
        const hasResult = [project.sizingResult, project.gridResult, project.offgridResult]
                .some(function (result) { return result && Object.keys(result).length > 0 })
        if (!hasResult) {
            AppController.toast("Calculez d'abord le dimensionnement ou le système avant de créer le rapport.", 6500)
            return
        }
        const d = AppController.resultsDiagnosis
        if (d.ready !== true) {
            AppController.toast(d.error || "Vérification des résultats en cours, veuillez patienter.", 4500)
            return
        }
        if (d.stale === true) {
            AppController.toast(staleMessage(d), 6500)
            return
        }
        persistClient()
        if (!AppController.exportCurrentReport(openPreview))
            AppController.toast("Impossible de démarrer la création du rapport.", 4500)
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 12

        OseAlert {
            visible: root.diagnosis.stale === true
            kind: "warning"
            text: root.staleMessage(root.diagnosis)
        }
        RowLayout {
            visible: root.diagnosis.stale === true
            Layout.fillWidth: true
            spacing: 8
            OseBtn {
                text: "Aller au dimensionnement"
                kind: "outline"
                onClicked: AppController.currentTab = (Projects.currentProject.installType === "offgrid" ? "offgrid" : "sizing")
            }
        }

        OseCard {
            title: "Client"
            GridLayout {
                columns: 2
                Layout.fillWidth: true
                Label { text: "Nom" }
                TextField { id: clientName; Layout.fillWidth: true }
                Label { text: "E-mail" }
                TextField { id: clientEmail; Layout.fillWidth: true }
                Label { text: "Tél." }
                TextField { id: clientPhone; Layout.fillWidth: true }
                Label { text: "Adresse" }
                TextField { id: clientAddr; Layout.fillWidth: true }
                Label { text: "Code postal" }
                TextField { id: clientZip; Layout.fillWidth: true }
                Label { text: "Ville" }
                TextField { id: clientCity; Layout.fillWidth: true }
            }
        }

        OseCard {
            title: "Chantier"
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 12
                color: Theme.textDim
                text: (meta.location || "Lieu —")
                      + " · " + (meta.Ppeak || 0) + " kWc"
                      + " · tilt " + (meta.tilt || 0) + "° / az " + (meta.azimuth || 0) + "°"
                      + " · " + (meta.installType || "grid")
            }
        }

        OseAlert {
            kind: "warning"
            text: Qt.platform.os === "linux"
                  ? "Les CGV CB4TECH sont fournies dans les sources LaTeX. Ajoutez-les au PDF uniquement si elles s’appliquent à votre client professionnel."
                  : "Les CGV CB4TECH jointes sont destinées exclusivement aux clients professionnels. Vérifiez les conditions applicables avant transmission."
        }

        OseCard {
            title: "Contenu du rapport"
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 12
                color: Theme.textDim
                text: Qt.platform.os === "linux"
                      ? "Dossier client : synthèse, site et hypothèses, bilan mensuel, chaîne énergétique, économies et recettes. Si les résultats ne permettent pas l’édition client, le PDF est marqué « Brouillon technique — ne pas transmettre »."
                      : "Informations du projet · Configuration · Production et indicateurs · Bilan financier · Démarches · CGV CB4TECH."
            }
        }

        Flow {
            Layout.fillWidth: true
            spacing: 8
            OseBtn {
                text: AppController.exportReportBusy ? "Création du rapport…" : (Ui.isPhone ? "Aperçu" : "Aperçu du rapport PDF")
                enabled: !AppController.exportReportBusy
                kind: "outline"
                onClicked: root.exportReport(true)
            }
            OseBtn {
                text: Qt.platform.os === "linux" ? "Exporter PDF + LaTeX modifiable" : "Exporter le rapport PDF"
                enabled: !AppController.exportReportBusy
                onClicked: root.exportReport(false)
            }
            OseBtn {
                text: AppController.exportJsonBusy ? "Export JSON en cours…" : "Export JSON"
                enabled: !AppController.exportJsonBusy
                kind: "flat"
                onClicked: {
                    root.persistClient()
                    AppController.exportProjectsJson(false)
                }
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            font.pixelSize: 11
            color: Theme.textDim
            text: (Qt.platform.os === "linux"
                   ? "Le PDF et les sources LaTeX sont enregistrés ensemble. Pour ajouter les références et quantités du devis, modifiez sections/materiel.tex, puis recompilez le fichier principal. "
                   : "")
                  + "Le devis reste un PDF distinct. Le rapport ne présente pas le prix de l’installation."
        }
    }

    Component.onCompleted: refresh()
}
