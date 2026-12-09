import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import OpenSolarEnergy
import "controls"

ApplicationWindow {
    id: window
    visible: true
    title: "Open Solar Energy"
    width: 1400
    height: 900
    minimumWidth: 360
    minimumHeight: 560
    color: Theme.background

    Material.theme: Material.Light
    Material.background: Theme.background
    Material.foreground: Theme.text
    Material.primary: Theme.primary
    Material.accent: Theme.accent

    ChangelogDialog { id: changelogDialog }
    NewProjectDialog { id: newProjectDialog }
    HistoryDialog { id: historyDialog }
    MaterielDialog { id: materielDialog }
    ShareDialog { id: shareDialog }
    JoinDialog { id: joinDialog }
    SyncDialog { id: syncDialog }
    EditClientDialog { id: editClientDialog }
    PdfPreviewDialog { id: reportPreviewDialog }

    property bool quitPending: false
    property bool updatePending: false
    function showToast(msg, ms) { toast.show(msg, ms || 2800) }
    function continueSafeQuit() {
        if (!quitPending || AppController.historyTransitionBusy || AppController.exportJsonBusy
                || AppController.exportZipBusy || AppController.importJsonBusy
                || AppController.refreshResultsBusy || AppController.exportReportBusy) return
        if (Projects.requestFlush()) {
            if (updatePending) {
                updatePending = false
                Updater.installAfterSave()
                quitPending = false // Android reste ouvert ; sur PC l'installateur quitte.
            } else {
                Qt.quit()
            }
        }
    }
    function requestSafeQuit() {
        if (quitPending) return
        quitPending = true
        continueSafeQuit()
        if (quitPending)
            showToast(AppController.exportReportBusy ? "Création du rapport PDF avant fermeture…"
                      : AppController.refreshResultsBusy ? "Recalcul en cours avant fermeture…"
                      : AppController.importJsonBusy ? "Import JSON en cours avant fermeture…"
                      : AppController.exportJsonBusy ? "Export JSON en cours avant fermeture…"
                      : AppController.exportZipBusy ? "Export ZIP en cours avant fermeture…"
                      : "Enregistrement des projets avant fermeture…", 5000)
    }

    Shortcut {
        sequences: [StandardKey.Save]
        enabled: AppController.inWorkspace && !Projects.saveBlocked && !window.quitPending
        onActivated: {
            AppController.autoSave("Ctrl+S")
            Projects.updateCurrent({})
            Projects.requestFlush()
            window.showToast("Enregistrement demandé")
        }
    }

    onClosing: function (close) {
        close.accepted = false
        if (Qt.platform.os !== "android") {
            requestSafeQuit()
            return
        }
        if (changelogDialog.opened) { changelogDialog.close(); return }
        if (newProjectDialog.opened) { newProjectDialog.close(); return }
        if (historyDialog.opened) { historyDialog.close(); return }
        if (materielDialog.opened) { materielDialog.close(); return }
        if (shareDialog.opened) { shareDialog.close(); return }
        if (joinDialog.opened) { joinDialog.close(); return }
        if (syncDialog.opened) { syncDialog.close(); return }
        if (editClientDialog.opened) { editClientDialog.close(); return }
        if (reportPreviewDialog.opened) { reportPreviewDialog.close(); return }
        if (Updater.updateAvailable || Updater.downloading || Updater.readyToInstall
                || Updater.checking || Updater.failed) {
            Updater.dismiss()
            return
        }
        if (AppController.handleBack())
            return
        requestSafeQuit()
    }

    Component.onCompleted: {
        Ui.windowWidth = width
        Ui.windowHeight = height
        if (Qt.platform.os === "android")
            showMaximized()
        // Vérif silencieuse au démarrage (bandeau si une release GitHub est plus récente)
        startupUpdateCheck.restart()
    }

    onWidthChanged: Ui.windowWidth = width
    onHeightChanged: Ui.windowHeight = height

    Timer {
        id: startupUpdateCheck
        interval: 2500
        repeat: false
        onTriggered: {
            if (!Updater.checking && !Updater.downloading)
                Updater.check()
        }
    }

    // PackageInstaller Android : remonter besoin de permission / succès / erreur
    Timer {
        id: installPollTimer
        interval: 800
        repeat: true
        running: Qt.platform.os === "android"
                 && (Updater.readyToInstall || Updater.downloading
                     || Updater.statusMessage.indexOf("Installation") >= 0
                     || Updater.statusMessage.indexOf("autorisez") >= 0)
        onTriggered: Updater.pollNativeInstallStatus()
    }

    Connections {
        target: Updater
        function onInstallRequested() {
            window.updatePending = true
            window.requestSafeQuit()
        }
        function onChangelogChanged() {
            if (Updater.hasWhatsNew && !Updater.updateAvailable
                && !Updater.downloading && !Updater.readyToInstall)
                changelogDialog.openWhatsNew()
        }
        function onStatusMessageChanged() {
            // Idle + message = à jour / erreur réseau sans bandeau
            if (!Updater.updateAvailable && !Updater.downloading && !Updater.readyToInstall
                    && !Updater.checking && !Updater.failed
                    && Updater.statusMessage.length > 0)
                window.showToast(Updater.statusMessage, 3200)
        }
    }

    Connections {
        target: Projects
        function onCurrentChanged() {
            if (Projects.currentId.length > 0)
                AppController.openWorkspace()
        }
        function onErrorOccurred(message) { window.showToast(message, 6000) }
        function onSaveSettled(ok) {
            if (!window.quitPending) return
            if (ok) {
                window.continueSafeQuit()
            } else {
                window.quitPending = false
                window.updatePending = false
                window.showToast("Fermeture annulée : les projets ne sont pas enregistrés.", 7000)
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        enabled: !window.quitPending
        anchors.topMargin: Qt.platform.os === "android" ? 4 : 0
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: saveErrorRow.implicitHeight + 20
            visible: Projects.saveError.length > 0
            color: "#fdecea"
            RowLayout {
                id: saveErrorRow
                anchors.fill: parent
                anchors.margins: 10
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: Projects.saveError + (Projects.saveBlocked
                          ? " — modifications désactivées. Restaurez le fichier puis relancez sa lecture."
                          : "")
                    color: "#8b1a1a"
                }
                Button {
                    text: Projects.saveBlocked ? "Relire" : "Réessayer"
                    visible: Projects.saveBlocked || (Projects.saveDirty && !Projects.savePending)
                    onClicked: {
                        if (Projects.saveBlocked) Projects.load()
                        else Projects.requestFlush()
                    }
                }
            }
        }

        Rectangle {
            id: updateBanner
            Layout.fillWidth: true
            Layout.preferredHeight: visible ? (Ui.isPhone ? 72 : 56) : 0
            // PC + téléphone : même bandeau (téléchargement APK / AppImage via GitHub Releases)
            visible: Updater.updateAvailable || Updater.downloading || Updater.readyToInstall
                     || Updater.failed
            color: Updater.failed ? "#fdecea" : Theme.surfaceHigh
            RowLayout {
                anchors.fill: parent
                anchors.margins: 12
                spacing: 8
                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    font.weight: Font.DemiBold
                    text: {
                        if (Updater.checking) return "Vérification des mises à jour…"
                        if (Updater.downloading)
                            return Updater.statusMessage.length > 0 ? Updater.statusMessage : "Téléchargement…"
                        if (Updater.readyToInstall)
                            return "Version " + Updater.latestVersion + " prête"
                        if (Updater.failed)
                            return Updater.statusMessage.length > 0 ? Updater.statusMessage : "Échec de la mise à jour"
                        return "Version " + Updater.latestVersion + " disponible"
                    }
                }
                Button {
                    flat: true
                    visible: !Updater.downloading && !Updater.checking
                    text: Updater.failed ? "Réessayer"
                         : (Updater.readyToInstall ? "Installer"
                         : (Updater.canInstall ? "Mettre à jour" : "Télécharger"))
                    onClicked: {
                        if (Updater.failed) {
                            Updater.startUpdate()
                            return
                        }
                        if (Updater.readyToInstall) { Updater.install(); return }
                        if (Updater.releaseNotes.length > 0)
                            changelogDialog.openPending()
                        else
                            Updater.startUpdate()
                    }
                }
                ToolButton {
                    visible: !Updater.downloading && !Updater.checking
                    text: "✕"
                    onClicked: Updater.dismiss()
                }
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            enabled: !Projects.saveBlocked

            // Remonter Hub / Workspace à chaque bascule — évite le layout cassé
            // après visible:false (ColumnLayout + Repeater).
            Loader {
                id: hubLoader
                anchors.fill: parent
                active: !AppController.inWorkspace
                visible: active
                sourceComponent: HubView {
                    onRequestNewProject: newProjectDialog.open()
                    onRequestJoin: joinDialog.open()
                    onRequestMateriel: materielDialog.open()
                    onRequestSyncSend: syncDialog.openSend()
                    onRequestSyncReceive: syncDialog.openReceive()
                }
            }

            Loader {
                id: workspaceLoader
                anchors.fill: parent
                active: AppController.inWorkspace
                visible: active
                sourceComponent: WorkspaceView {
                    onRequestHistory: historyDialog.open()
                    onRequestClose: AppController.closeWorkspace()
                    onRequestMateriel: materielDialog.open()
                    onRequestShare: shareDialog.open()
                    onRequestEditClient: {
                        if (Projects.currentId.length > 0)
                            editClientDialog.openForCurrent()
                    }
                }
            }

            OseToast {
                id: toast
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                z: 100
            }

            Connections {
                target: AppController
                function onHistoryTransitionFinished(ok) {
                    if (window.quitPending) window.continueSafeQuit()
                }
                function onImportJsonFinished(ok, error) {
                    if (!ok && window.quitPending) {
                        window.quitPending = false
                        window.updatePending = false
                    }
                    window.showToast(ok ? "Projet importé" : "Import JSON échoué : " + error,
                                     ok ? 3000 : 6000)
                }
                function onImportJsonBusyChanged() {
                    if (window.quitPending && !AppController.importJsonBusy)
                        window.continueSafeQuit()
                }
                function onRefreshResultsFinished(ok, error) {
                    if (window.quitPending && !ok) {
                        window.quitPending = false
                        window.updatePending = false
                        window.showToast("Fermeture annulée : " + error, 7000)
                    }
                }
                function onRefreshResultsBusyChanged() {
                    if (window.quitPending && !AppController.refreshResultsBusy)
                        window.continueSafeQuit()
                }
                function onExportReportFinished(ok, path, error, openPreview, attached) {
                    if (window.quitPending && (!ok || !attached)) {
                        window.quitPending = false
                        window.updatePending = false
                    }
                    if (!ok) {
                        window.showToast("Échec du rapport PDF : " + error, 7000)
                        return
                    }
                    if (!attached)
                        window.showToast(error + " Fichier : " + path, 9000)
                    if (window.quitPending) return
                    if (openPreview) {
                        reportPreviewDialog.openPath(path, "Aperçu — Rapport d'étude")
                    } else if (PdfExport.openPdf(path)) {
                        if (attached) window.showToast(Qt.platform.os === "linux"
                            ? "Rapport PDF ouvert. Les sources LaTeX sont dans le même dossier."
                            : "Rapport d'étude PDF créé et ouvert")
                    } else {
                        window.showToast("Rapport PDF créé, mais son ouverture a échoué : " + path, 6500)
                    }
                }
                function onExportReportBusyChanged() {
                    if (window.quitPending && !AppController.exportReportBusy)
                        window.continueSafeQuit()
                }
                function onExportZipFinished(ok, path, error, fallback) {
                    if (window.quitPending && !ok) {
                        window.quitPending = false
                        window.updatePending = false
                        window.showToast("Fermeture annulée : l’export ZIP a échoué. " + error, 7000)
                    }
                }
                function onExportZipBusyChanged() {
                    if (window.quitPending && !AppController.exportZipBusy)
                        window.continueSafeQuit()
                }
                function onExportJsonFinished(ok, path, error) {
                    if (window.quitPending && !ok) {
                        window.quitPending = false
                        window.updatePending = false
                        window.showToast("Fermeture annulée : l’export JSON a échoué. " + error, 7000)
                    }
                }
                function onExportJsonBusyChanged() {
                    if (window.quitPending && !AppController.exportJsonBusy)
                        window.continueSafeQuit()
                }
                function onToastRequested(message, ms) { toast.show(message, ms) }
                function onMaterielRequested() { materielDialog.open() }
            }
        }
    }
}
