pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts

ApplicationWindow {
    id: win
    visible: true
    title: "HUM · " + qsTr("Settings")
    width: 496; height: 704
    minimumWidth: 360; minimumHeight: 420
    color: theme.background
    font { family: "Noto Sans"; pixelSize: 14 }
    Material.theme: theme.light ? Material.Light : Material.Dark
    Material.foreground: theme.foreground
    Material.background: theme.background
    Material.accent: theme.accent

    readonly property color ink: theme.foreground
    readonly property color secondary: Qt.alpha(ink, 0.72)
    readonly property color rule: Qt.alpha(ink, 0.12)
    readonly property color field: Qt.alpha(ink, 0.066)
    readonly property var styles: ["sharp", "modern", "rounded", "glass", "capsule", "halo", "duo", "custom"]
    readonly property var palettes: ["cover", "omarchy", "dusk", "lagoon", "peach", "matcha", "paper", "mono", "manual"]
    readonly property bool manual: palettes[paletteBox.currentIndex] === "manual"
    readonly property bool invalid: manual && !(bg.valid && fg.valid && accent.valid)
    readonly property bool badKeys: !expandKey.combo || !toggleKey.combo || expandKey.combo === toggleKey.combo
    readonly property bool conflict: expandKey.busy || toggleKey.busy
    property bool failed: false
    property bool applied: false
    // Keep an edit in progress intact when the file watcher reports a previous save.
    property var initial: prefs.values
    Component.onCompleted: initial = prefs.values
    property int bandMask: initial.pulseBands
    readonly property var frequencies: ["47", "94", "141–188", "234–328", "375–516", "563–844",
                                        "891–1359", "1406–2203", "2250–3516", "3563–5625", "5672–8953", "9000–15000"]
    readonly property var draft: ({
        style: styles[styleBox.currentIndex], palette: palettes[paletteBox.currentIndex],
        bg: bg.valid ? bg.text : initial.bg, fg: fg.valid ? fg.text : initial.fg,
        accent: accent.valid ? accent.text : initial.accent,
        radius: Math.round(radiusBox.value), opacity: Math.round(opacityBox.value),
        sensitivity: Math.round(gain.value),
        pulseBands: bandMask, pulseSensitivity: Math.round(pulseGain.value),
        expandKey: expandKey.combo, toggleKey: toggleKey.combo,
        lyrics: lyricsBox.checked, fontFamily: fontBox.displayText || initial.fontFamily,
        scale: Math.round(sizeSlider.value), autoHide: idleBox.checked, idleMinutes: Math.round(minutes.value),
        motion: motion.checked, glow: glow.checked, hover: hoverBox.checked, https: web.checked
    })
    onDraftChanged: { failed = false; applied = false }

    // A clipped ScrollView does not follow keyboard focus by itself.
    onActiveFocusItemChanged: {
        const item = activeFocusItem
        let ancestor = item
        while (ancestor && ancestor !== form) ancestor = ancestor.parent
        if (!ancestor) return
        const view = scroll.contentItem as Flickable
        const top = item.mapToItem(form, 0, 0).y
        const bottom = top + item.height
        if (top < view.contentY) view.contentY = top
        else if (bottom > view.contentY + view.height) view.contentY = bottom - view.height
    }

    function commit(closeAfter: bool) {
        if (invalid) {
            const bad = !bg.valid ? bg : !fg.valid ? fg : accent
            bad.forceActiveFocus()
            bad.selectAll()
            return
        }
        if (badKeys || conflict) {
            const key = !expandKey.combo || expandKey.busy ? expandKey : toggleKey
            key.forceActiveFocus()
            key.selectAll()
            return
        }
        failed = !prefs.saveSettings(draft, startup.checked)
        if (failed) return
        applied = true
        if (closeAfter) close()
    }
    Shortcut { sequence: "Escape"; onActivated: win.close() }
    Shortcut { sequences: [StandardKey.Save]; onActivated: win.commit(true) }
    Shortcut { sequences: [StandardKey.Close]; onActivated: win.close() }

    component Caption: Text {
        color: win.secondary
        horizontalAlignment: Text.AlignLeft
        font { family: "Noto Sans"; pixelSize: 12; weight: Font.Medium }
        wrapMode: Text.Wrap
    }
    component Line: Rectangle {
        Layout.fillWidth: true
        implicitHeight: 1
        color: win.rule
    }
    component Choice: ComboBox {
        id: choice
        // Keep the model stable so a live language switch never resets selection.
        required property list<string> labels
        model: labels.length
        displayText: labels[currentIndex] || ""
        popup.y: height + 4
        popup.padding: 3
        popup.height: Math.min(40 * labels.length + 6, 286, win.height - 32)
        popup.margins: 8
        popup.background: Rectangle {
            color: Qt.tint(theme.background, win.field)
            border.color: win.rule
            radius: Math.max(12, theme.radius)
            antialiasing: true
        }
        delegate: ItemDelegate {
            required property int index
            width: choice.popup.availableWidth
            height: 40
            text: choice.labels[index] || ""
            highlighted: choice.highlightedIndex === index
            font: choice.font
        }
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Layout.preferredWidth: 1
        implicitHeight: 40
        leftPadding: mirrored ? 30 : 12
        rightPadding: mirrored ? 12 : 30
        font { family: "Noto Sans"; pixelSize: 14; weight: Font.Medium }
        Material.roundedScale: theme.radius
        background: Rectangle {
            radius: Math.max(12, theme.radius)
            antialiasing: true
            color: choice.hovered ? Qt.alpha(win.ink, 0.1) : win.field
            border.color: choice.visualFocus ? theme.accent : win.rule
        }
        contentItem: Text {
            text: choice.displayText
            horizontalAlignment: Text.AlignLeft
            verticalAlignment: Text.AlignVCenter
            color: win.ink
            font: choice.font
            elide: Text.ElideRight
        }
    }
    component KeyField: TextField {
        id: keyField
        required property string label
        readonly property string combo: prefs.chord(text)
        readonly property bool busy: prefs.occupied.indexOf(combo) >= 0
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        implicitHeight: 38
        maximumLength: 48
        leftPadding: 12; rightPadding: 12; topPadding: 0; bottomPadding: 0
        font { family: "Noto Sans"; pixelSize: 13; capitalization: Font.AllUppercase }
        color: win.ink
        Accessible.name: label
        selectByMouse: true
        LayoutMirroring.enabled: false
        background: Rectangle {
            color: win.field
            border.color: !keyField.combo || keyField.busy ? theme.colors.red : keyField.activeFocus ? theme.accent : win.rule
            radius: Math.max(12, theme.radius)
            antialiasing: true
        }
    }
    component ColorField: TextField {
        id: hex
        required property string label
        readonly property bool valid: /^#[0-9a-fA-F]{6}$/.test(text)
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Layout.preferredWidth: 1
        implicitHeight: 38
        maximumLength: 7
        leftPadding: 26; rightPadding: 4; topPadding: 0; bottomPadding: 0
        font { family: "Noto Sans"; pixelSize: 13 }
        color: win.ink
        Accessible.name: label
        selectByMouse: true
        LayoutMirroring.enabled: false
        background: Rectangle {
            color: win.field
            border.color: !hex.valid ? theme.colors.red : hex.activeFocus ? theme.accent : win.rule
            radius: Math.max(12, theme.radius)
            antialiasing: true
            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                x: 8; width: 12; height: 12; radius: 6
                color: hex.valid ? hex.text : "transparent"
                border.color: Qt.alpha(win.ink, 0.45)
            }
        }
    }
    component Adjust: RowLayout {
        id: adjust
        required property string label
        required property string unit
        property bool prominent: false
        property alias controlName: slider.objectName
        property alias from: slider.from
        property alias to: slider.to
        property alias value: slider.value
        Layout.fillWidth: true
        spacing: 10
        Caption {
            text: adjust.label
            Layout.preferredWidth: adjust.prominent ? implicitWidth : 90
            color: win.ink
            font.pixelSize: adjust.prominent ? 14 : 13
            font.weight: adjust.prominent ? Font.DemiBold : Font.Medium
        }
        Slider {
            id: slider
            Layout.fillWidth: true
            Layout.minimumWidth: 40
            implicitHeight: 36
            stepSize: 1
            snapMode: Slider.SnapAlways
            Accessible.name: adjust.label
        }
        Rectangle {
            implicitWidth: adjust.prominent ? 60 : 50
            implicitHeight: 28
            radius: 14
            color: adjust.prominent ? Qt.alpha(theme.accent, 0.16) : "transparent"
            Caption {
                anchors.fill: parent
                text: Math.round(adjust.value).toLocaleString(Qt.locale(translator.language), "f", 0) + adjust.unit
                horizontalAlignment: adjust.prominent ? Text.AlignHCenter : Text.AlignRight
                verticalAlignment: Text.AlignVCenter
                font.pixelSize: adjust.prominent ? 13 : 12
                font.weight: adjust.prominent ? Font.DemiBold : Font.Medium
                color: adjust.prominent ? win.ink : win.secondary
            }
        }
    }
    component Toggle: AbstractButton {
        id: toggle
        property string detail
        Layout.fillWidth: true
        checkable: true
        horizontalPadding: 4
        Accessible.role: Accessible.CheckBox
        Accessible.description: detail
        implicitHeight: Math.max(40, copy.implicitHeight + 10)
        background: Rectangle {
            radius: Math.max(12, theme.radius)
            antialiasing: true
            color: toggle.hovered ? Qt.alpha(win.ink, 0.04) : "transparent"
            border.color: toggle.visualFocus ? theme.accent : "transparent"
        }
        contentItem: Item {
            Column {
                id: copy
                anchors.left: parent.left
                anchors.right: track.left
                anchors.rightMargin: 16
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2
                Caption {
                    width: parent.width
                    text: toggle.text
                    font.pixelSize: 14
                    color: win.ink
                }
                Caption {
                    width: parent.width
                    visible: !!toggle.detail
                    text: toggle.detail
                    font.weight: Font.Normal
                }
            }
            Rectangle {
                id: track
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: 38; height: 22; radius: 11
                color: toggle.checked ? theme.accent : Qt.alpha(win.ink, 0.2)
                Rectangle {
                    x: toggle.checked !== toggle.mirrored ? 19 : 3
                    y: 3; width: 16; height: 16; radius: 8
                    color: toggle.checked ? theme.accentForeground : win.ink
                    Behavior on x { NumberAnimation { duration: motion.checked ? 115 : 0 } }
                }
            }
        }
    }
    component ActionButton: Button {
        id: button
        property bool primary: false
        Material.roundedScale: theme.radius
        implicitHeight: 38
        topInset: 0; bottomInset: 0
        implicitWidth: Math.max(80, contentItem.implicitWidth + 28)
        background: Rectangle {
            radius: Math.max(12, theme.radius)
            antialiasing: true
            color: button.primary ? theme.accent : button.hovered ? Qt.alpha(win.ink, 0.12) : win.field
            border.color: button.visualFocus ? win.ink : "transparent"
            opacity: button.down ? 0.76 : 1
        }
        contentItem: Text {
            text: button.text
            font { family: "Noto Sans"; pixelSize: 13; weight: Font.DemiBold }
            color: button.primary ? theme.accentForeground : win.ink
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    ColumnLayout {
        anchors.horizontalCenter: parent.horizontalCenter
        height: parent.height
        width: Math.min(544, parent.width - (parent.width < 420 ? 32 : 52))
        spacing: 0
        LayoutMirroring.enabled: Qt.locale(translator.language).textDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 18
            Layout.bottomMargin: 14
            spacing: 10
            Text {
                text: "HUM"
                color: win.ink
                font { family: "Noto Sans"; pixelSize: 21; weight: Font.Bold }
            }
            Caption { text: qsTr("Settings"); font.pixelSize: 16 }
            Item { Layout.fillWidth: true }
            Caption {
                text: hoverBox.checked ? qsTr("Desktop hover") : qsTr("Click-through")
                font.pixelSize: 12
            }
            Rectangle {
                implicitWidth: 8; implicitHeight: 8; radius: 4
                color: hoverBox.checked ? theme.colors.orange : theme.colors.green
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: win.height < 550 ? 84 : 120
            color: Qt.alpha(win.ink, theme.light ? 0.09 : 0.07)
            radius: Math.max(12, theme.radius)
            antialiasing: true
            HudCard {
                objectName: "preview"
                anchors.centerIn: parent
                cfg: win.draft
                // Fit the maximum size once so every slider step changes the preview.
                scale: win.draft.scale / 100 * Math.min(1, (parent.width - 22) / (width * sizeSlider.to / 100),
                                                       (parent.height - 16) / (height * sizeSlider.to / 100))
                media: ({title: "Midnight Sun", artist: "Soft Focus"})
                art: ({tint: "#8661c9"})
                frame: ({bars: [0.2, 0.4, 0.7, 0.45, 0.9, 0.6, 0.38, 0.54, 0.72, 0.45, 0.26, 0.12]})
            }
        }
        Adjust {
            id: sizeSlider
            Layout.topMargin: 8
            prominent: true
            controlName: "sizeSlider"; label: qsTr("Window size"); unit: "%"
            from: 75; to: 160; value: win.initial.scale
        }
        Line { Layout.topMargin: 6 }
        ScrollView {
            id: scroll
            objectName: "settingsScroll"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 12
            contentWidth: availableWidth
            contentHeight: form.implicitHeight
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            readonly property bool overflow: contentHeight > availableHeight
            ScrollBar.vertical.width: 8
            ScrollBar.vertical.policy: overflow ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            ColumnLayout {
                id: form
                readonly property int gutter: scroll.overflow ? 14 : 0
                x: scroll.mirrored ? gutter : 0
                width: scroll.availableWidth - gutter
                spacing: win.manual || win.styles[styleBox.currentIndex] === "custom" || win.height < 630 ? 4 : 12
                GridLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 4
                    Layout.bottomMargin: 4
                    columns: 2
                    columnSpacing: 12; rowSpacing: 6
                    uniformCellWidths: true
                    Caption { id: shapeLabel; text: qsTr("Style") }
                    Caption { id: colorLabel; text: qsTr("Palette") }
                    Choice {
                        id: styleBox
                        objectName: "styleBox"
                        Accessible.name: shapeLabel.text
                        labels: [qsTr("Sharp"), qsTr("Modern"), qsTr("Rounded"), qsTr("Liquid Glass"),
                                 qsTr("Capsule"), "Halo", "Duo", qsTr("Custom")]
                        currentIndex: win.styles.indexOf(win.initial.style)
                    }
                    Choice {
                        id: paletteBox
                        objectName: "paletteBox"
                        Accessible.name: colorLabel.text
                        labels: [qsTr("Cover"), "Omarchy", "Dusk", "Lagoon", "Peach", "Matcha",
                                 "Paper", "Mono", qsTr("Manual")]
                        currentIndex: win.palettes.indexOf(win.initial.palette)
                    }
                }
                GridLayout {
                    visible: win.manual
                    Layout.fillWidth: true
                    Layout.bottomMargin: 4
                    columns: 3
                    columnSpacing: 8; rowSpacing: 5
                    uniformCellWidths: true
                    Caption { text: bg.label }
                    Caption { text: fg.label }
                    Caption { text: accent.label }
                    ColorField { id: bg; objectName: "bg"; label: qsTr("Background"); text: win.initial.bg }
                    ColorField { id: fg; objectName: "fg"; label: qsTr("Text"); text: win.initial.fg }
                    ColorField { id: accent; objectName: "accent"; label: qsTr("Accent"); text: win.initial.accent }
                }
                Adjust {
                    id: radiusBox
                    visible: win.styles[styleBox.currentIndex] === "custom"
                    controlName: "radiusBox"; label: qsTr("Radius"); unit: " px"
                    from: 0; to: 32; value: win.initial.radius
                }
                Adjust {
                    id: opacityBox
                    visible: styleBox.currentIndex !== 3
                    controlName: "opacityBox"; label: qsTr("Opacity"); unit: "%"
                    from: 70; to: 100; value: win.initial.opacity
                }
                Caption { id: fontLabel; text: qsTr("Player font") }
                Choice {
                    id: fontBox; objectName: "fontBox"
                    Accessible.name: fontLabel.text
                    labels: prefs.fonts
                    currentIndex: labels.indexOf(win.initial.fontFamily)
                }
                Line { Layout.topMargin: 5; Layout.bottomMargin: 4 }
                Adjust {
                    id: gain
                    controlName: "sensitivity"; label: qsTr("Spectrum sensitivity"); unit: "%"
                    from: 50; to: 300; value: win.initial.sensitivity
                }
                Toggle {
                    id: motion; objectName: "motion"
                    text: qsTr("Motion")
                    detail: qsTr("Pulse to the beat and animate transitions.")
                    checked: win.initial.motion
                }
                Toggle {
                    id: glow; objectName: "glow"
                    text: qsTr("Edge glow"); checked: win.initial.glow
                }
                Line { Layout.topMargin: 4; Layout.bottomMargin: 4 }
                RowLayout {
                    Layout.fillWidth: true
                    Text {
                        text: qsTr("Pulse bands")
                        font { family: "Noto Sans"; pixelSize: 14; weight: Font.DemiBold }
                        color: win.ink
                    }
                    Item { Layout.fillWidth: true }
                    Repeater {
                        model: [qsTr("Bass"), qsTr("All"), qsTr("None")]
                        ActionButton {
                            required property int index
                            required property string modelData
                            implicitWidth: contentItem.implicitWidth + 16
                            implicitHeight: 30
                            text: modelData
                            primary: win.bandMask === [3, 4095, 0][index]
                            onClicked: win.bandMask = [3, 4095, 0][index]
                        }
                    }
                }
                Caption {
                    Layout.fillWidth: true
                    text: qsTr("Select the bars that trigger the pulse and glow, from bass to treble.")
                }
                RowLayout {
                    objectName: "pulseBands"
                    Layout.fillWidth: true
                    uniformCellSizes: true
                    spacing: 4
                    Repeater {
                        model: 12
                        AbstractButton {
                            id: band
                            required property int index
                            readonly property bool selected: (win.bandMask & (1 << index)) !== 0
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            implicitHeight: 56
                            text: (index + 1) + " · " + win.frequencies[index] + " Hz"
                            Accessible.role: Accessible.CheckBox
                            Accessible.checked: selected
                            Accessible.name: text
                            ToolTip.visible: hovered || visualFocus
                            ToolTip.delay: 350
                            ToolTip.text: text
                            onClicked: win.bandMask ^= 1 << index
                            background: Rectangle {
                                color: band.selected ? Qt.alpha(theme.accent, 0.15) : win.field
                                radius: 8
                                antialiasing: true
                                border.color: band.visualFocus ? win.ink : band.hovered ? theme.accent : "transparent"
                            }
                            contentItem: Item {
                                Rectangle {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    y: 17 - height / 2
                                    width: 5; height: 24; radius: 2.5
                                    color: band.selected ? theme.accent : Qt.alpha(win.ink, 0.28)
                                }
                                Text {
                                    anchors.horizontalCenter: parent.horizontalCenter
                                    anchors.bottom: parent.bottom; anchors.bottomMargin: 5
                                    text: band.index + 1
                                    font { family: "Noto Sans"; pixelSize: 11; weight: Font.DemiBold }
                                    color: band.selected ? theme.accent : win.secondary
                                }
                            }
                        }
                    }
                }
                Adjust {
                    id: pulseGain
                    controlName: "pulseSensitivity"; label: qsTr("Pulse sensitivity"); unit: "%"
                    from: 50; to: 300; value: win.initial.pulseSensitivity
                    enabled: win.bandMask !== 0
                    opacity: enabled ? 1 : 0.5
                }
                Line { Layout.topMargin: 4; Layout.bottomMargin: 4 }
                Toggle {
                    id: startup; objectName: "autostart"
                    text: qsTr("Start at login")
                    detail: qsTr("Show the compact card when you sign in.")
                    checked: prefs.autostart
                    onToggled: { win.applied = false; win.failed = false }
                }
                Toggle {
                    id: hoverBox; objectName: "hoverBox"
                    text: qsTr("Expand on hover")
                    detail: qsTr("Captures the pointer over the card. Leave off for games.")
                    checked: win.initial.hover
                }
                Toggle {
                    id: idleBox; objectName: "autoHide"
                    text: qsTr("Hide when idle")
                    detail: qsTr("Show again when playback resumes, unless hidden manually.")
                    checked: win.initial.autoHide
                }
                Adjust {
                    id: minutes
                    controlName: "idleMinutes"; label: qsTr("Hide after"); unit: " min"
                    from: 1; to: 60; value: win.initial.idleMinutes
                    enabled: idleBox.checked
                    opacity: enabled ? 1 : 0.5
                }
                Toggle {
                    id: lyricsBox; objectName: "lyrics"
                    text: qsTr("Synced lyrics")
                    detail: qsTr("Send title, artist, album and duration to LRCLIB for timed lyrics.")
                    checked: win.initial.lyrics
                }
                Toggle {
                    id: web; objectName: "web"
                    text: qsTr("Allow HTTPS artwork")
                    detail: qsTr("Fetch covers from addresses supplied by the player.")
                    checked: win.initial.https
                }
                Line { Layout.topMargin: 5; Layout.bottomMargin: 4 }
                Text {
                    text: qsTr("Keyboard shortcuts")
                    color: win.ink
                    font { family: "Noto Sans"; pixelSize: 14; weight: Font.DemiBold }
                }
                Caption {
                    Layout.fillWidth: true
                    text: qsTr("Type a combination, e.g. Super+Shift+M.")
                }
                Caption { text: expandKey.label; Layout.topMargin: 4 }
                KeyField {
                    id: expandKey; objectName: "expandKey"
                    label: qsTr("Expand / collapse"); text: win.initial.expandKey
                }
                Caption { text: toggleKey.label; Layout.topMargin: 4 }
                KeyField {
                    id: toggleKey; objectName: "toggleKey"
                    label: qsTr("Show / hide"); text: win.initial.toggleKey
                }
            }
        }
        Line { Layout.topMargin: 8 }
        Caption {
            id: notice
            objectName: "notice"
            Layout.fillWidth: true
            Layout.topMargin: 8
            visible: win.invalid || win.badKeys || win.conflict || win.failed || backend.s.configError
            color: win.ink
            text: win.invalid ? qsTr("Enter each color as #RRGGBB.")
                : win.badKeys ? qsTr("Enter two different shortcuts with a modifier and a letter, digit or F1–F24.")
                : win.conflict ? qsTr("This shortcut is already in use by Hyprland.")
                : win.failed ? qsTr("Could not save. Check file permissions.") : qsTr("Invalid settings")
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 14
            Layout.bottomMargin: 18
            spacing: 8
            ActionButton { text: qsTr("Cancel"); onClicked: win.close() }
            Item { Layout.fillWidth: true }
            ActionButton {
                objectName: "apply"
                text: win.applied ? qsTr("Applied") : qsTr("Apply")
                onClicked: win.commit(false)
            }
            ActionButton {
                objectName: "save"; primary: true
                text: qsTr("Save"); onClicked: win.commit(true)
            }
        }
    }
}
