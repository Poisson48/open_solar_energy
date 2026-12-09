import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import OpenSolarEnergy

OseDialog {
    id: root
    title: "Partager le projet"
    showAccept: false

    property string qrPath: ""
    property string qrStatus: ""
    property int qrRequestId: 0
    property bool qrBusy: false

    function requestQr() {
        qrPath = ""
        qrStatus = "Génération du QR…"
        qrBusy = true
        qrRequestId = AppController.makeQrPngAsync(Share.lastInvite)
    }

    Connections {
        target: AppController
        function onQrPngReady(requestId, path, error) {
            if (requestId !== root.qrRequestId)
                return
            root.qrBusy = false
            root.qrPath = path
            root.qrStatus = error
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: "Publie un snapshot chiffré (AES-GCM) sur des relais Nostr (kind 30078) et génère une clé courte / URI."
            color: Theme.textDim
        }

        Button {
            text: Share.busy ? "Publication…" : "Publier sur Nostr"
            enabled: !Share.busy && Projects.currentId.length > 0
            Material.background: Theme.primary
            Material.foreground: "#fff"
            onClicked: {
                AppController.publishCurrentProject()
            }
        }

        Connections {
            target: Share
            function onLastInviteChanged() {
                if (Share.lastInvite.length) {
                    root.requestQr()
                }
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WrapAnywhere
            text: Share.lastInvite.length ? Share.lastInvite : (Share.status || "—")
            color: Theme.text
        }

        Image {
            asynchronous: true
            visible: root.qrPath.length > 0
            source: root.qrPath.length ? ("file://" + root.qrPath) : ""
            Layout.preferredWidth: 180
            Layout.preferredHeight: 180
            fillMode: Image.PreserveAspectFit
        }

        Label {
            visible: Share.lastInvite.length > 0 && root.qrPath.length === 0
            text: root.qrStatus || "QR indisponible — copiez l’invite ci-dessus."
            color: Theme.textDim
            font.pixelSize: 12
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
        }

        RowLayout {
            Button {
                text: "Enregistrer l’invite"
                enabled: Share.lastInvite.length > 0
                flat: true
                onClicked: AppController.saveTextFile("invite-ose.txt", Share.lastInvite)
            }
            Button {
                text: "Régénérer QR"
                enabled: Share.lastInvite.length > 0 && !root.qrBusy
                flat: true
                onClicked: root.requestQr()
            }
        }
    }
}
