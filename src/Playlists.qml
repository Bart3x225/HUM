pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Shapes

// Your playlists on Spotify or Tidal and their songs, below the controls. The card never takes
// the keyboard, so everything here works with the pointer alone.
Item {
    id: shelf
    required property HudCard hud
    readonly property var songs: backend.library
    readonly property string kind: songs.kind
    readonly property bool finding: kind === "search"
    readonly property bool tidal: backend.s.service === "tidal"
    readonly property string problem: (tidal ? {
        login: qsTr("Connect Tidal again in Settings."),
        network: qsTr("No connection to Tidal."),
        limit: qsTr("Tidal's request limit is used up. Try again later."),
        device: qsTr("Could not open the Tidal app. Is it installed?"),
        refused: qsTr("Tidal refused. Check your app on its developer page."),
        service: qsTr("Tidal did not answer correctly. Try again.")
    } : {
        login: qsTr("Connect Spotify again in Settings."),
        network: qsTr("No connection to Spotify."),
        limit: qsTr("Spotify's request limit is used up. Try again later."),
        premium: qsTr("This needs Spotify Premium."),
        device: qsTr("Open Spotify first, then choose a song."),
        hidden: qsTr("Spotify does not share this list, but you can play it."),
        refused: qsTr("Spotify refused. Check your app on its developer page."),
        service: qsTr("Spotify did not answer correctly. Try again.")
    })[songs.error] || ""
    clip: true

    component Glyph: AbstractButton {
        id: glyph
        required property string path
        property bool solid: false
        width: 32; height: 32
        focusPolicy: Qt.NoFocus
        hoverEnabled: true
        opacity: down ? 0.65 : 1
        Accessible.name: text
        background: Rectangle {
            radius: 16
            color: glyph.solid ? shelf.hud.accent : Qt.alpha(shelf.hud.ink, glyph.hovered ? 0.14 : 0)
        }
        contentItem: Item {
            Shape {
                anchors.centerIn: parent
                width: 20; height: 20
                scale: glyph.solid ? 0.8 : 1
                antialiasing: true
                preferredRendererType: Shape.CurveRenderer
                ShapePath {
                    readonly property color pigment: !glyph.solid ? shelf.hud.ink : shelf.hud.accent.hslLightness > 0.56 ? "#111116" : "white"
                    fillColor: glyph.solid ? pigment : "transparent"
                    strokeColor: glyph.solid ? "transparent" : pigment
                    strokeWidth: 1.7
                    capStyle: ShapePath.RoundCap
                    joinStyle: ShapePath.RoundJoin
                    PathSvg { path: glyph.path }
                }
            }
        }
    }

    Rectangle {
        x: 18; width: parent.width - 36; height: 1
        color: Qt.alpha(shelf.hud.ink, 0.16)
    }
    Item {
        id: header
        x: 12; y: 5
        width: parent.width - 24; height: 32
        Glyph {
            objectName: "libraryBack"
            visible: shelf.songs.inside
            anchors.left: parent.left
            text: shelf.kind === "pick" ? qsTr("Cancel") : qsTr("Back to playlists")
            path: "M12 4.5L6.5 10L12 15.5"
            onClicked: shelf.songs.ask("back")
        }
        Text {
            objectName: "libraryTitle"
            visible: !shelf.finding
            anchors.fill: parent
            anchors.leftMargin: shelf.songs.inside ? 38 : 8
            anchors.rightMargin: shelf.songs.inside ? 42 : 76
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignLeft
            textFormat: Text.PlainText
            elide: Text.ElideRight
            text: shelf.songs.title || qsTr("Playlists")
            color: shelf.hud.ink
            font { family: shelf.hud.face; pixelSize: 13; weight: Font.DemiBold }
        }
        Glyph {
            objectName: "libraryPlay"
            visible: shelf.kind === "list" || (shelf.kind === "liked" && !shelf.tidal)
            anchors.right: parent.right
            solid: true
            text: qsTr("Play the whole playlist")
            path: "M5.5 4.9Q5.5 2.1 7.9 3.5L16.3 8.5Q18.8 10 16.3 11.5L7.9 16.5Q5.5 17.9 5.5 15.1Z"
            onClicked: shelf.songs.ask("play")
        }
        Row {
            visible: !shelf.songs.inside
            anchors.right: parent.right
            spacing: 2
            Glyph {
                objectName: "libraryNext"
                visible: !shelf.tidal // Its API has no queue.
                text: qsTr("Up next")
                path: "M3 5H17 M3 10H11 M3 15H11 M14 9.5V16L18.5 12.8Z"
                onClicked: shelf.songs.ask("upnext")
            }
            Glyph {
                objectName: "librarySearch"
                text: qsTr("Search")
                path: "M3.5 8.8A5.3 5.3 0 1 0 14.1 8.8A5.3 5.3 0 1 0 3.5 8.8 M12.7 12.7L17 17"
                onClicked: shelf.songs.ask("search")
            }
        }
        TextField {
            id: query
            objectName: "libraryQuery"
            visible: shelf.finding
            enabled: visible
            anchors.fill: parent
            anchors.leftMargin: 38
            anchors.rightMargin: 4
            padding: 0; leftPadding: 10; rightPadding: 10
            maximumLength: 200
            color: shelf.hud.ink
            placeholderText: activeFocus || text ? "" : qsTr("Song or artist")
            placeholderTextColor: Qt.alpha(shelf.hud.ink, 0.6)
            selectionColor: shelf.hud.accent
            font { family: shelf.hud.face; pixelSize: 13 }
            Accessible.name: qsTr("Search")
            background: Rectangle {
                radius: Math.min(10, shelf.hud.curve)
                color: Qt.alpha(shelf.hud.ink, 0.1)
                border.color: query.activeFocus ? shelf.hud.accent : "transparent"
            }
            onVisibleChanged: if (visible) { clear(); forceActiveFocus() }
            onTextEdited: pause.restart()
            onAccepted: { pause.stop(); shelf.songs.ask("find", -1, text) }
            Keys.onEscapePressed: shelf.songs.ask("back")
            Timer { id: pause; interval: 450; onTriggered: shelf.songs.ask("find", -1, query.text) }
        }
    }
    ListView {
        id: list
        objectName: "libraryList"
        x: 12
        y: 40
        height: Math.max(0, parent.height - y - (notice.visible ? notice.implicitHeight + 6 : 0))
        width: parent.width - 24
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        model: shelf.songs
        function loadMore() { if (atYEnd && count && shelf.songs.more && !shelf.songs.loading && !shelf.songs.error) shelf.songs.ask("more") }
        onAtYEndChanged: loadMore()
        onCountChanged: Qt.callLater(loadMore)
        ScrollBar.vertical: ScrollBar { width: 6; policy: list.contentHeight > list.height ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff }
        delegate: AbstractButton {
            id: row
            required property int index
            required property string name
            required property string detail
            required property bool queueable
            readonly property bool idle: shelf.kind === "queue" // Spotify cannot jump within its queue.
            readonly property string lead: (shelf.hud.media.artist || "").split(", ")[0]
            readonly property bool current: shelf.songs.inside && name === shelf.hud.media.title && detail.startsWith(lead)
            objectName: "song" + index
            width: ListView.view.width - 8
            height: 38
            focusPolicy: Qt.NoFocus
            hoverEnabled: true
            opacity: down && !idle ? 0.65 : 1
            text: detail ? name + ", " + detail : name
            Accessible.name: text
            onClicked: if (!idle) shelf.songs.ask(shelf.kind === "pick" ? "choose" : shelf.songs.inside ? "play" : "open", index)
            background: Rectangle {
                radius: Math.min(10, shelf.hud.curve)
                color: Qt.alpha(shelf.hud.ink, row.hovered && !row.idle ? 0.12 : 0)
            }
            contentItem: Item {
                Text {
                    x: 8; y: 3
                    width: parent.width - (plus.visible ? 46 : 16)
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    text: row.name
                    color: row.current ? shelf.hud.accent : shelf.hud.ink
                    font { family: shelf.hud.face; pixelSize: 13; weight: Font.Medium }
                }
                Text {
                    x: 8; y: 20
                    width: parent.width - (plus.visible ? 46 : 16)
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    text: row.detail
                    color: shelf.hud.ink
                    opacity: 0.66
                    font { family: shelf.hud.face; pixelSize: 11 }
                }
                Glyph {
                    id: plus
                    objectName: "queue" + row.index
                    visible: row.queueable && !row.idle
                    anchors { right: parent.right; rightMargin: 4; verticalCenter: parent.verticalCenter }
                    text: qsTr("Add to the queue")
                    path: "M10 5V15 M5 10H15"
                    onClicked: shelf.songs.ask("queue", row.index)
                }
            }
            padding: 0
        }
    }
    Text {
        id: notice
        objectName: "libraryNotice"
        x: 20
        width: parent.width - 40
        y: list.count ? parent.height - implicitHeight - 2 : 40 + (parent.height - 40 - implicitHeight) / 2
        visible: !!text
        horizontalAlignment: Text.AlignHCenter
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        text: shelf.problem || (list.count ? "" : shelf.songs.loading ? qsTr("Loading…")
                                : shelf.finding ? (query.text ? qsTr("Nothing found.") : qsTr("Type a song or an artist."))
                                : shelf.kind === "queue" ? qsTr("The queue is empty.")
                                : shelf.kind === "pick" ? qsTr("You have no playlists of your own yet.")
                                : shelf.songs.inside ? qsTr("This playlist is empty.") : qsTr("No playlists yet."))
        color: shelf.hud.ink
        font { family: shelf.hud.face; pixelSize: 12 }
        TapHandler {
            enabled: ["network", "service", "limit"].includes(shelf.songs.error)
            onTapped: shelf.songs.ask("retry")
        }
    }
}
