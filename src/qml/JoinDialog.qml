import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import OpenSolarEnergy

OseDialog {
    id: root
    title: "Rejoindre un projet"
    acceptText: "Importer"
    property string importError: ""
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
    onClosed: Share.cancelJoin()
    onOpened: importError = ""

    footer: RowLayout {
        spacing: 8
        Item { Layout.fillWidth: true }
        Button { flat: true; text: "Annuler"; onClicked: root.close() }
        Button {
            text: Share.busy ? "Import en cours…" : root.acceptText
            enabled: inviteField.text.length > 8 && !Share.busy
            Material.background: Theme.primary
            Material.foreground: "white"
            onClicked: {
                root.importError = ""
                Share.join(inviteField.text)
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: Theme.textDim
            text: "Collez une URI opensolar://, une clé OSE-… ou un payload opensolar:."
        }
        TextArea {
            id: inviteField
            Layout.fillWidth: true
            Layout.preferredHeight: 120
            wrapMode: TextEdit.Wrap
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            text: root.importError || Share.status
            color: root.importError ? "#c62828" : Theme.textDim
        }
    }

    Connections {
        target: AppController
        function onSharedProjectImportFinished(ok) {
            if (ok)
                root.close()
            else
                root.importError = "Impossible d’importer le projet. Vérifiez l’état de la sauvegarde."
        }
    }
}
