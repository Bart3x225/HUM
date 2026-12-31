import QtQuick
import QtQuick.Window
Window {
    id: win; title: "HUM pointer probe"; visible: true; visibility: Window.FullScreen
    color: "#162028"; property int clicks: 0; property int wheels: 0; property int keys: 0
    Text {
        anchors.centerIn: parent; color: "white"; font.pixelSize: 24
        text: "focus="+win.active+" click="+win.clicks+" wheel="+win.wheels+" key="+win.keys+" x="+Math.round(ma.mouseX)+" y="+Math.round(ma.mouseY)
    }
    MouseArea {
        id: ma; anchors.fill: parent; hoverEnabled: true; focus: true
        onClicked: { win.clicks++; console.log("probe-click", win.clicks, win.active) }
        onWheel: { win.wheels++; console.log("probe-wheel", win.wheels, win.active) }
        Keys.onPressed: event => { if(event.key===Qt.Key_Escape) win.close(); else win.keys++ }
    }
}
