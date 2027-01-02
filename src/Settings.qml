pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import "scenes.js" as Scenes

ApplicationWindow {
    id: win
    visible: true
    title: "HUM · " + qsTr("Settings")
    width: 1120; height: 780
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
    readonly property var styles: ["sharp", "modern", "rounded", "glass", "capsule", "halo", "duo", "custom"].concat(found)
    // Read once: a style unlocked while this window is open must not change the choice.
    property var found: prefs.found()
    Connections {
        target: prefs
        function onUnlockedChanged() {
            const chosen = styleBox.currentIndex
            win.found = prefs.found()
            styleBox.currentIndex = chosen
        }
    }
    readonly property bool secret: styleBox.currentIndex > 7 // It brings its own colors and font.
    // Changes to such styles. They also apply when a song brings the look along.
    property var looks: ({})
    property var editing: [] // The values the editor starts with; empty for ordinary styles.
    readonly property string chosen: secret ? styles[styleBox.currentIndex] || "" : ""
    onChosenChanged: edit()
    function original(): var {
        return Object.assign({cover: false, font: true, effect: true, typed: false, kick: 100, opacity: Math.round(opacityBox.value)},
                             Scenes.sceneLooks[chosen])
    }
    function edit() {
        editing = chosen ? [Object.assign(original(), looks[chosen])] : []
    }
    function tweak(key: string, value: var) {
        if (!chosen) return
        const plain = original(), own = Object.assign({}, looks[chosen])
        if ((own[key] ?? plain[key]) === value) return
        if (value === plain[key]) delete own[key]
        else own[key] = value
        const next = Object.assign({}, looks)
        if (Object.keys(own).length) next[chosen] = own
        else delete next[chosen]
        looks = next
    }
    readonly property var palettes: ["cover"].concat(system ? ["omarchy"] : [], ["dusk", "lagoon", "peach", "matcha", "paper", "mono", "manual"])
    readonly property bool windows: Qt.platform.os === "windows"
    readonly property bool tidal: windows || !!backend.s.tidal // Only Windows has the official app.
    readonly property bool system: windows || prefs.omarchy // Has colors of its own to follow.
    readonly property var glowStyles: ["soft", "neon", "rainbow", "breathe"]
    readonly property var languages: ["auto", "en", "pl", "da"]
    readonly property bool manual: !secret && palettes[paletteBox.currentIndex] === "manual"
    readonly property bool invalid: !!wrongColor || (manual && !(bg.valid && fg.valid && accent.valid))
    property ColorField wrongColor: null // In the editor of a style.
    readonly property bool badKeys: expandKey.bad || toggleKey.bad || likeKey.bad || expandKey.combo === toggleKey.combo
                                    || (!!likeKey.combo && [expandKey.combo, toggleKey.combo].includes(likeKey.combo))
    readonly property bool conflict: expandKey.busy || toggleKey.busy || (likeKey.busy && likeKey.combo !== initial.likeKey)
    property bool failed: false
    property bool applied: false
    // Keep an edit in progress intact when the file watcher reports a previous save.
    property var initial: prefs.values
    Component.onCompleted: {
        initial = prefs.values
        looks = initial.looks || ({})
        edit()
    }
    property int bandMask: initial.pulseBands
    readonly property var frequencies: ["47", "94", "141–188", "234–328", "375–516", "563–844",
                                        "891–1359", "1406–2203", "2250–3516", "3563–5625", "5672–8953", "9000–15000"]
    readonly property var draft: ({
        style: styles[styleBox.currentIndex], palette: palettes[paletteBox.currentIndex],
        bg: bg.valid ? bg.text : initial.bg, fg: fg.valid ? fg.text : initial.fg,
        accent: accent.valid ? accent.text : initial.accent,
        radius: Math.round(radiusBox.value), opacity: Math.round(opacityBox.value),
        sensitivity: Math.round(gain.value),
        pulseBands: bandMask, pulseSensitivity: Math.round(pulseGain.value), pulsePeak: peakBox.checked,
        expandKey: expandKey.combo, toggleKey: toggleKey.combo, likeKey: likeKey.combo,
        stream: streamBox.checked, gameSafe: gameBox.checked, surprises: surpriseBox.checked, looks: looks,
        lyrics: lyricsBox.checked, fontFamily: fontBox.displayText || initial.fontFamily,
        scale: Math.round(sizeSlider.value), autoHide: idleBox.checked, idleMinutes: Math.round(minutes.value),
        motion: motion.checked, glow: glow.checked, hover: hoverBox.checked, https: web.checked,
        glowStyle: glowStyles[glowBox.currentIndex], glowStrength: Math.round(glowStrength.value),
        glowSize: Math.round(glowSize.value), glowReact: Math.round(glowReact.value),
        sparks: sparksBox.checked, dust: dustBox.checked, ripple: rippleBox.checked,
        particleAmount: Math.round(amount.value), follow: followBox.checked,
        language: languages[languageBox.currentIndex], updates: updatesBox.checked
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

    // Shows a friend's look in the preview; only Save keeps it.
    function wear(look: var) {
        looks = look.looks || ({})
        styleBox.currentIndex = styles.indexOf(look.style)
        paletteBox.currentIndex = palettes.indexOf(look.palette)
        bg.text = look.bg; fg.text = look.fg; accent.text = look.accent
        radiusBox.value = look.radius; opacityBox.value = look.opacity
        fontBox.currentIndex = prefs.fonts.indexOf(look.fontFamily)
        glow.checked = look.glow; glowBox.currentIndex = glowStyles.indexOf(look.glowStyle)
        glowStrength.value = look.glowStrength; glowSize.value = look.glowSize; glowReact.value = look.glowReact
        sparksBox.checked = look.sparks; dustBox.checked = look.dust; rippleBox.checked = look.ripple
        amount.value = look.particleAmount
        edit()
    }
    function commit(closeAfter: bool) {
        if (invalid) {
            const bad = wrongColor ? wrongColor : !bg.valid ? bg : !fg.valid ? fg : accent
            bad.forceActiveFocus()
            bad.selectAll()
            return
        }
        if (badKeys || conflict) {
            const key = expandKey.bad || expandKey.busy ? expandKey : toggleKey.bad || toggleKey.busy || expandKey.combo === toggleKey.combo ? toggleKey : likeKey
            key.forceActiveFocus()
            key.selectAll()
            return
        }
        failed = !prefs.saveSettings(draft, startup.checked)
        if (failed) return
        applied = true
        if (closeAfter) close()
    }
    // Switch the language right away; Cancel closes this window, so nothing sticks.
    readonly property string speech: languages[languageBox.currentIndex]
    onSpeechChanged: translator.choose(speech)

    component Tile: Rectangle {
        id: tile
        required property int slot
        property string title
        default property alias content: body.data
        readonly property int column: form.plan.findIndex(c => c.includes(slot))
        width: form.columnWidth
        height: body.implicitHeight + 24
        x: (scroll.mirrored ? form.columns - 1 - column : column) * (width + form.gap)
           + (scroll.mirrored ? form.gutter : 0)
        y: form.above(slot, column)
        radius: Math.max(14, theme.radius)
        antialiasing: true
        color: Qt.alpha(win.ink, theme.light ? 0.045 : 0.035)
        border.color: Qt.alpha(win.ink, 0.07)
        ColumnLayout {
            id: body
            x: 16; y: 12
            width: parent.width - 32
            spacing: 6
            Text {
                Layout.bottomMargin: 2
                text: tile.title
                color: win.ink
                font { family: "Noto Sans"; pixelSize: 15; weight: Font.Bold }
            }
        }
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
        property bool optional: false
        readonly property string combo: prefs.chord(text)
        readonly property bool bad: !combo && !(optional && !text.trim())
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
            border.color: keyField.bad || keyField.busy ? theme.colors.red : keyField.activeFocus ? theme.accent : win.rule
            radius: Math.max(12, theme.radius)
            antialiasing: true
        }
    }
    component PlainField: TextField {
        id: plain
        required property string label
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        implicitHeight: 38
        leftPadding: 12; rightPadding: 12; topPadding: 0; bottomPadding: 0
        font { family: "Noto Sans"; pixelSize: 13 }
        color: win.ink
        Accessible.name: label
        selectByMouse: true
        LayoutMirroring.enabled: false
        background: Rectangle {
            color: win.field
            border.color: plain.activeFocus ? theme.accent : win.rule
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
            // Values are rounded on read; snapping would dot the whole track.
            snapMode: Slider.NoSnap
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
        leftPadding: 8; rightPadding: 8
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
        width: parent.width - (parent.width < 420 ? 32 : 48)
        spacing: 0
        LayoutMirroring.enabled: Qt.locale(translator.language).textDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 14
            Layout.bottomMargin: 12
            spacing: 10
            Text {
                text: "HUM"
                color: win.ink
                font { family: "Noto Sans"; pixelSize: 21; weight: Font.Bold }
            }
            Caption { text: qsTr("Settings"); font.pixelSize: 16 }
            Item { Layout.fillWidth: true }
            Rectangle {
                visible: win.width >= 560
                implicitWidth: 8; implicitHeight: 8; radius: 4
                color: hoverBox.checked ? theme.colors.orange : theme.colors.green
            }
            Caption {
                visible: win.width >= 560
                Layout.rightMargin: 10
                text: hoverBox.checked ? qsTr("Desktop hover") : qsTr("Click-through")
            }
            Caption { id: languageLabel; visible: win.width >= 560; text: qsTr("Language") }
            Choice {
                id: languageBox; objectName: "languageBox"
                Layout.fillWidth: false
                Layout.preferredWidth: 148
                Accessible.name: languageLabel.text
                labels: [qsTr("Automatic"), "English", "Polski", "Dansk"]
                currentIndex: win.languages.indexOf(win.initial.language)
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: win.height < 550 ? 100 : 124
            color: Qt.alpha(win.ink, theme.light ? 0.09 : 0.07)
            radius: Math.max(14, theme.radius)
            antialiasing: true
            clip: true
            HudCard {
                id: sample
                objectName: "preview"
                anchors.centerIn: parent
                cfg: win.draft
                // Fit the maximum size once so every slider step changes the preview.
                scale: win.draft.scale / 100 * Math.min(1, (parent.width - 40) / (width * sizeSlider.to / 100),
                                                       (parent.height - 34) / (height * sizeSlider.to / 100))
                media: ({title: "Midnight Sun", artist: "Soft Focus", playing: true})
                art: ({tint: "#8661c9"})
                // A made-up beat, so glow and particles can be judged without music.
                property real beat: 0
                property int tick: 0
                frame: ({bars: [0.2, 0.4, 0.7, 0.45, 0.9, 0.6, 0.38, 0.54, 0.72, 0.45, 0.26, 0.12], pulse: beat})
                Timer {
                    interval: 40; repeat: true
                    running: win.active && motion.checked
                             && (glow.checked || sparksBox.checked || dustBox.checked || rippleBox.checked)
                    onRunningChanged: if (!running) sample.beat = 0
                    onTriggered: {
                        sample.tick = (sample.tick + 1) % 26
                        sample.beat = sample.tick === 0 ? 0.95 : sample.tick === 13 ? 0.55
                                    : peakBox.checked ? Math.max(0, sample.beat - 0.08) : sample.beat * 0.68
                    }
                }
            }
        }
        Adjust {
            id: sizeSlider
            Layout.topMargin: 6
            prominent: true
            controlName: "sizeSlider"; label: qsTr("Window size"); unit: "%"
            from: 75; to: 160; value: win.initial.scale
        }
        ScrollView {
            id: scroll
            objectName: "settingsScroll"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 6
            contentWidth: availableWidth
            contentHeight: form.implicitHeight
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            readonly property bool overflow: contentHeight > availableHeight
            ScrollBar.vertical.width: 8
            ScrollBar.vertical.policy: overflow ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            Item {
                id: form
                // Room for the scroll bar is always kept, so tiles never jump sideways.
                readonly property int gutter: 14
                readonly property int gap: 12
                readonly property int columns: Math.max(1, Math.min(4, Math.floor((width - gutter + gap) / (318 + gap))))
                readonly property real columnWidth: (width - gutter - gap * (columns - 1)) / columns
                // Fixed places per column count: opening an option never reshuffles tiles.
                readonly property var plan: [
                    [[0, 1, 2, 3, 4, 5, 8, 10, 9, 6, 7]],
                    [[0, 3, 6, 7, 10], [1, 2, 4, 5, 8, 9]],
                    [[0, 4, 8], [1, 2, 6, 10], [3, 5, 7, 9]],
                    [[0, 6], [1, 2, 9], [3, 5, 8], [4, 7, 10]]
                ][columns - 1]
                readonly property var tiles: [lookTile, glowTile, particleTile, soundTile, behaviourTile, onlineTile, keysTile, updatesTile, spotifyTile, streamTile, tidalTile]
                function above(slot: int, column: int): real {
                    let y = 0
                    for (const other of plan[column] || []) {
                        if (other === slot) break
                        if (other !== 10 || win.tidal) y += (tiles[other] as Item).height + gap
                    }
                    return y
                }
                width: scroll.availableWidth
                implicitHeight: Math.max(...plan.map(c => above(-1, plan.indexOf(c)))) - gap

                Tile {
                    id: lookTile; slot: 0; title: qsTr("Look")
                    GridLayout {
                        Layout.fillWidth: true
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
                                     qsTr("Capsule"), "Halo", "Duo", qsTr("Custom")].concat(win.found.map(name => ({
                                         soul: qsTr("Soul"), "soul-blue": qsTr("Blue Soul"), fire: qsTr("Fire"),
                                         terminal: qsTr("Terminal"), "terminal-blue": qsTr("Blue Terminal"), blocks: qsTr("Blocks")
                                     })[name]))
                            currentIndex: win.styles.indexOf(win.initial.style)
                        }
                        Choice {
                            id: paletteBox
                            objectName: "paletteBox"
                            enabled: !win.secret
                            opacity: enabled ? 1 : 0.5
                            Accessible.name: colorLabel.text
                            labels: [qsTr("Cover")].concat(win.system ? [win.windows ? "Windows" : "Omarchy"] : [],
                                                           ["Dusk", "Lagoon", "Peach", "Matcha", "Paper", "Mono", qsTr("Manual")])
                            currentIndex: win.palettes.indexOf(win.initial.palette)
                        }
                    }
                    GridLayout {
                        visible: win.manual
                        Layout.fillWidth: true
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
                        visible: styleBox.currentIndex !== 3 && !win.secret
                        controlName: "opacityBox"; label: qsTr("Opacity"); unit: "%"
                        from: 70; to: 100; value: win.initial.opacity
                    }
                    Repeater {
                        model: win.editing
                        ColumnLayout {
                            id: editor
                            required property var modelData
                            property bool ready: false // Ignore the values set while it is being built.
                            Component.onCompleted: ready = true
                            Component.onDestruction: win.wrongColor = null
                            function set(key: string, value: var) { if (ready) win.tweak(key, value) }
                            component LookColor: ColorField {
                                id: paint
                                required property string key
                                text: editor.modelData[key]
                                onTextChanged: {
                                    if (valid) editor.set(key, text.toLowerCase())
                                    if (!editor.ready) return
                                    if (!valid) win.wrongColor = paint
                                    else if (win.wrongColor === paint) win.wrongColor = null
                                }
                            }
                            Layout.fillWidth: true
                            spacing: 6
                            Toggle {
                                id: fromCover; objectName: "lookCover"
                                text: qsTr("Colors from the cover")
                                checked: editor.modelData.cover
                                onCheckedChanged: editor.set("cover", checked)
                            }
                            GridLayout {
                                visible: !fromCover.checked
                                Layout.fillWidth: true
                                columns: 3
                                columnSpacing: 8; rowSpacing: 5
                                uniformCellWidths: true
                                Caption { text: qsTr("Background") }
                                Caption { text: qsTr("Text") }
                                Caption { text: qsTr("Accent") }
                                LookColor { objectName: "lookBase"; key: "base"; label: qsTr("Background") }
                                LookColor { objectName: "lookInk"; key: "ink"; label: qsTr("Text") }
                                LookColor { objectName: "lookAccent"; key: "accent"; label: qsTr("Accent") }
                            }
                            Toggle {
                                objectName: "lookEffect"
                                text: win.chosen === "fire" ? qsTr("Flames instead of bars")
                                    : win.chosen === "blocks" ? qsTr("Falling blocks instead of bars")
                                    : win.chosen.startsWith("soul") ? qsTr("Beating heart") : qsTr("Screen lines and cursor")
                                checked: editor.modelData.effect
                                onCheckedChanged: editor.set("effect", checked)
                            }
                            Toggle {
                                objectName: "lookTyped"
                                text: qsTr("Type the text letter by letter")
                                checked: editor.modelData.typed
                                onCheckedChanged: editor.set("typed", checked)
                            }
                            Toggle {
                                objectName: "lookFont"
                                visible: !!editor.modelData.face
                                text: qsTr("Font of this style")
                                checked: editor.modelData.font
                                onCheckedChanged: editor.set("font", checked)
                            }
                            Adjust {
                                controlName: "lookCurve"; label: qsTr("Radius"); unit: " px"
                                from: 0; to: 32; value: editor.modelData.curve
                                onValueChanged: editor.set("curve", Math.round(value))
                            }
                            Adjust {
                                controlName: "lookOpacity"; label: qsTr("Opacity"); unit: "%"
                                from: 70; to: 100; value: editor.modelData.opacity
                                onValueChanged: editor.set("opacity", Math.round(value))
                            }
                            Adjust {
                                controlName: "lookKick"; label: qsTr("Bounce"); unit: "%"
                                from: 0; to: 300; value: editor.modelData.kick
                                onValueChanged: editor.set("kick", Math.round(value))
                            }
                            Caption {
                                Layout.fillWidth: true
                                text: qsTr("Your changes also apply when a song brings this look.")
                            }
                            ActionButton {
                                objectName: "lookReset"
                                text: qsTr("Restore the original")
                                enabled: !!win.looks[win.chosen] || !!win.wrongColor
                                opacity: enabled ? 1 : 0.5
                                onClicked: {
                                    const next = Object.assign({}, win.looks)
                                    delete next[win.chosen]
                                    win.looks = next
                                    win.edit()
                                }
                            }
                        }
                    }
                    Caption { id: fontLabel; text: qsTr("Player font") }
                    Choice {
                        id: fontBox; objectName: "fontBox"
                        Accessible.name: fontLabel.text
                        labels: prefs.fonts
                        currentIndex: labels.indexOf(win.initial.fontFamily)
                    }
                    Toggle {
                        id: motion; objectName: "motion"
                        text: qsTr("Motion")
                        detail: qsTr("Pulse to the beat and animate transitions.")
                        checked: win.initial.motion
                    }
                    Toggle {
                        id: surpriseBox; objectName: "surprises"
                        text: qsTr("Surprises")
                        detail: qsTr("Some songs change how the card looks and unlock a style. Found: %1 of %2.").arg(win.found.length).arg(prefs.hidden)
                        checked: win.initial.surprises
                    }
                    Caption { text: qsTr("Share your look"); Layout.topMargin: 4 }
                    PlainField {
                        id: themeField; objectName: "themeCode"
                        property string message
                        label: qsTr("Look code")
                        placeholderText: activeFocus || text ? "" : qsTr("Paste a friend's code")
                        placeholderTextColor: win.secondary
                        maximumLength: 2000
                        onTextEdited: message = ""
                        onAccepted: useTheme.clicked()
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        ActionButton {
                            objectName: "themeCopy"
                            text: qsTr("Copy mine")
                            onClicked: {
                                themeField.text = prefs.shareLook(win.draft)
                                themeField.selectAll(); themeField.copy()
                                themeField.message = qsTr("Copied. Send it to a friend.")
                            }
                        }
                        ActionButton {
                            id: useTheme; objectName: "themeUse"
                            text: qsTr("Use code")
                            enabled: !!themeField.text.trim()
                            opacity: enabled ? 1 : 0.5
                            onClicked: {
                                const look = prefs.readLook(themeField.text, win.draft)
                                const ok = look.style !== undefined
                                const locked = ok && !win.styles.includes(look.style)
                                if (ok && !locked) win.wear(look)
                                themeField.message = locked ? qsTr("This style has to be discovered first.") : ok ? qsTr("This is how it looks. Save to keep it.") : qsTr("This code is damaged or incomplete.")
                            }
                        }
                    }
                    Caption {
                        objectName: "themeMessage"
                        Layout.fillWidth: true
                        visible: !!text
                        text: themeField.message
                    }
                }
                Tile {
                    id: glowTile; slot: 1; title: qsTr("Glow")
                    Toggle {
                        id: glow; objectName: "glow"
                        text: qsTr("Edge glow"); checked: win.initial.glow
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 6
                        enabled: glow.checked
                        opacity: enabled ? 1 : 0.5
                        Choice {
                            id: glowBox; objectName: "glowBox"
                            Accessible.name: qsTr("Glow style")
                            labels: [qsTr("Soft"), "Neon", qsTr("Rainbow"), qsTr("Breathing")]
                            currentIndex: win.glowStyles.indexOf(win.initial.glowStyle)
                        }
                        Adjust {
                            id: glowStrength
                            controlName: "glowStrength"; label: qsTr("Intensity"); unit: "%"
                            from: 25; to: 300; value: win.initial.glowStrength
                        }
                        Adjust {
                            id: glowSize
                            controlName: "glowSize"; label: qsTr("Reach"); unit: " px"
                            from: 4; to: 32; value: win.initial.glowSize
                        }
                        Adjust {
                            id: glowReact
                            controlName: "glowReact"; label: qsTr("Beat response"); unit: "%"
                            from: 0; to: 200; value: win.initial.glowReact
                            enabled: motion.checked
                        }
                    }
                }
                Tile {
                    id: particleTile; slot: 2; title: qsTr("Particles")
                    Toggle {
                        id: sparksBox; objectName: "sparks"
                        text: qsTr("Sparks"); detail: qsTr("Fly off the edges on every beat.")
                        enabled: motion.checked; opacity: enabled ? 1 : 0.5
                        checked: win.initial.sparks
                    }
                    Toggle {
                        id: dustBox; objectName: "dust"
                        text: qsTr("Floating dust"); detail: qsTr("Calm specks inside the card.")
                        enabled: motion.checked; opacity: enabled ? 1 : 0.5
                        checked: win.initial.dust
                    }
                    Toggle {
                        id: rippleBox; objectName: "ripple"
                        text: qsTr("Beat wave"); detail: qsTr("A ring spreads out on strong hits.")
                        enabled: motion.checked; opacity: enabled ? 1 : 0.5
                        checked: win.initial.ripple
                    }
                    Adjust {
                        id: amount
                        controlName: "particleAmount"; label: qsTr("Amount"); unit: "%"
                        from: 25; to: 200; value: win.initial.particleAmount
                        enabled: motion.checked && (sparksBox.checked || dustBox.checked)
                        opacity: enabled ? 1 : 0.5
                    }
                }
                Tile {
                    id: soundTile; slot: 3; title: qsTr("Sound")
                    Adjust {
                        id: gain
                        controlName: "sensitivity"; label: qsTr("Spectrum sensitivity"); unit: "%"
                        from: 50; to: 300; value: win.initial.sensitivity
                    }
                    Caption {
                        Layout.topMargin: 4
                        text: qsTr("Pulse bands")
                        color: win.ink
                        font.pixelSize: 14
                    }
                    Caption {
                        Layout.fillWidth: true
                        text: qsTr("Select the bars that trigger the pulse and glow, from bass to treble.")
                    }
                    RowLayout {
                        Layout.fillWidth: true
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
                    Toggle {
                        id: peakBox; objectName: "pulsePeak"
                        text: "Peak"
                        detail: qsTr("Jump on strong hits, then settle evenly with the tempo. Trembling bass does not shake the card.")
                        checked: win.initial.pulsePeak
                    }
                }
                Tile {
                    id: behaviourTile; slot: 4; title: qsTr("Behavior")
                    Toggle {
                        id: gameBox; objectName: "gameSafe"
                        visible: prefs.canFollow
                        text: qsTr("Remember safe mode for each app")
                        detail: qsTr("Turn it on once in a game that uses the cursor. Other apps are not affected.")
                        checked: win.initial.gameSafe
                    }
                    Toggle {
                        id: followBox; objectName: "follow"
                        text: qsTr("Follow the active app")
                        detail: qsTr("Moves to the monitor you use and to the spot you chose for each app.")
                        visible: prefs.canFollow
                        checked: win.initial.follow
                    }
                    Toggle {
                        id: hoverBox; objectName: "hoverBox"
                        text: qsTr("Expand on hover")
                        detail: qsTr("Captures the pointer over the card. Leave off for games.")
                        checked: win.initial.hover
                    }
                    Toggle {
                        id: startup; objectName: "autostart"
                        text: qsTr("Start at login")
                        detail: qsTr("The card appears when you play something.")
                        checked: prefs.autostart
                        onToggled: { win.applied = false; win.failed = false }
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
                }
                Tile {
                    id: onlineTile; slot: 5; title: qsTr("Online")
                    Toggle {
                        id: lyricsBox; objectName: "lyrics"
                        text: qsTr("Synced lyrics")
                        detail: qsTr("Send title, artist, album and duration to LRCLIB for timed lyrics.")
                        checked: win.initial.lyrics
                    }
                    Toggle {
                        id: web; objectName: "web"
                        visible: !win.windows // Windows hands over the cover itself.
                        text: qsTr("Allow HTTPS artwork")
                        detail: qsTr("Fetch covers from addresses supplied by the player.")
                        checked: win.initial.https
                    }
                }
                component ServiceTile: Tile {
                    id: service
                    required property string key     // In the state, and in the names of controls.
                    property string prefix           // Of its commands.
                    required property string page    // Where an app is created.
                    required property string intro
                    required property string ready
                    required property string setup
                    required property string visit
                    required property var problems
                    readonly property var link: backend.s[key] || ({})
                    readonly property bool waiting: link.phase === "waiting"
                    readonly property bool linked: !!link.connected && !waiting
                    readonly property bool outdated: linked && !link.library
                    Caption {
                        objectName: service.key + "Status"
                        Layout.fillWidth: true
                        text: service.outdated ? qsTr("Connected, but newer features need your approval. Connect again once.")
                            : service.linked ? service.ready
                            : service.waiting ? qsTr("Approve HUM in your browser and keep this window open.")
                            : service.intro
                    }
                    ColumnLayout {
                        visible: !service.linked && !service.waiting
                        Layout.fillWidth: true
                        spacing: 6
                        Caption {
                            Layout.fillWidth: true
                            color: win.ink
                            text: service.setup
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: 8
                            PlainField {
                                id: redirectField; objectName: service.key + "Redirect"
                                label: "Redirect URI"
                                readOnly: true
                                text: service.link.redirect || ""
                            }
                            ActionButton {
                                objectName: service.key + "Copy"
                                text: qsTr("Copy")
                                onClicked: { redirectField.selectAll(); redirectField.copy() }
                            }
                        }
                        ActionButton {
                            text: service.visit
                            onClicked: Qt.openUrlExternally(service.page)
                        }
                        Caption {
                            Layout.fillWidth: true
                            color: win.ink
                            text: qsTr("2. Paste the Client ID of that app:")
                        }
                        PlainField {
                            id: clientField; objectName: service.key + "Client"
                            label: "Client ID"
                            maximumLength: 64
                            onAccepted: if (connectButton.enabled) connectButton.clicked()
                            // Typing would break a plain binding, and the value only matters once.
                            Component.onCompleted: text = service.link.client || ""
                            Connections {
                                target: service
                                function onLinkChanged() { if (!clientField.text && !clientField.activeFocus) clientField.text = service.link.client || "" }
                            }
                        }
                    }
                    Caption {
                        objectName: service.key + "Error"
                        Layout.fillWidth: true
                        visible: !!text
                        color: theme.colors.red
                        text: service.problems[service.link.error] || ({
                            timeout: qsTr("The sign-in took too long. Try again."),
                            browser: qsTr("Could not open the browser."),
                            save: qsTr("Could not save. Check file permissions.")
                        })[service.link.error] || ""
                    }
                    ActionButton {
                        objectName: service.key + "Again"
                        visible: service.outdated
                        primary: true
                        text: qsTr("Connect again")
                        onClicked: backend.library.ask(service.prefix + "connect", -1, service.link.client || "")
                    }
                    ActionButton {
                        id: connectButton; objectName: service.key + "Button"
                        primary: !service.linked && !service.waiting
                        enabled: !primary || !!clientField.text.trim()
                        opacity: enabled ? 1 : 0.5
                        text: service.linked ? qsTr("Disconnect") : service.waiting ? qsTr("Cancel") : qsTr("Connect")
                        onClicked: backend.library.ask(service.prefix + (service.linked ? "disconnect" : service.waiting ? "cancel" : "connect"), -1, clientField.text)
                    }
                }
                ServiceTile {
                    id: spotifyTile; slot: 8; title: "Spotify"
                    key: "spotify"
                    page: "https://developer.spotify.com/dashboard/create"
                    intro: qsTr("Choose playlists and songs on the card. Needs Spotify Premium and your own free Spotify app.")
                    ready: qsTr("Connected. The expanded card has your playlists, search, the queue and a heart for the current song.")
                    setup: qsTr("1. Create an app on Spotify's page. Select Web API and use this Redirect URI:")
                    visit: qsTr("Open Spotify's page")
                    problems: ({
                        client: qsTr("A Client ID has 32 characters: digits and letters a–f."),
                        denied: qsTr("Spotify was not connected."),
                        refused: qsTr("Spotify refused. Check your app on its developer page."),
                        network: qsTr("No connection to Spotify."),
                        port: qsTr("HUM could not wait for Spotify's answer.")
                    })
                }
                ServiceTile {
                    id: tidalTile; slot: 10; title: "Tidal · beta"
                    visible: win.tidal
                    key: "tidal"; prefix: "tidal-"
                    page: "https://developer.tidal.com/dashboard"
                    intro: qsTr("Choose playlists and songs on the card. Needs the Tidal app for Windows and your own free app on Tidal's developer page.")
                    ready: qsTr("Connected. The expanded card has your playlists, search and a heart for the current song.")
                    setup: qsTr("1. Create an app on Tidal's page. In its settings turn on the scopes collection, playlists (read and write) and search.read, and add this Redirect URI:")
                    visit: qsTr("Open Tidal's page")
                    problems: ({
                        client: qsTr("This is not a Client ID. Copy it from your app on Tidal's page."),
                        denied: qsTr("Tidal was not connected. Check the scopes and the Redirect URI of your app."),
                        refused: qsTr("Tidal refused. Check your app on its developer page."),
                        network: qsTr("No connection to Tidal."),
                        port: qsTr("HUM could not wait for Tidal's answer.")
                    })
                }
                Tile {
                    id: streamTile; slot: 9; title: qsTr("Streaming")
                    Toggle {
                        id: streamBox; objectName: "stream"
                        text: qsTr("Show the card on a stream")
                        detail: qsTr("Add one of these addresses as a source. Only this computer can open it.")
                        checked: win.initial.stream
                    }
                    Repeater {
                        model: [["OBS · " + qsTr("Browser source"), "http://127.0.0.1:8899/", "streamObs"],
                                ["TikTok LIVE Studio · " + qsTr("Link source"), "http://hum.bartserver.eu:8899/", "streamTikTok"]]
                        ColumnLayout {
                            id: address
                            required property var modelData
                            visible: streamBox.checked
                            Layout.fillWidth: true
                            spacing: 4
                            Caption { text: address.modelData[0] }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: 8
                                PlainField { id: link; objectName: address.modelData[2]; label: address.modelData[0]; readOnly: true; text: address.modelData[1] }
                                ActionButton { text: qsTr("Copy"); onClicked: { link.selectAll(); link.copy() } }
                            }
                        }
                    }
                    Caption {
                        Layout.fillWidth: true
                        visible: streamBox.checked
                        text: qsTr("Set the source to 720 × 208. Save the settings first.")
                    }
                }
                Tile {
                    id: updatesTile; slot: 7; title: qsTr("Updates")
                    Toggle {
                        id: updatesBox; objectName: "updates"
                        text: qsTr("Download updates")
                        detail: qsTr("Asks GitHub once a day. Installs only when you click Update.")
                        checked: win.initial.updates
                    }
                    RowLayout {
                        id: news
                        readonly property var next: backend.s.update || ({})
                        readonly property string phase: next.state || "none"
                        readonly property bool found: phase === "ready" || phase === "page"
                        Layout.fillWidth: true
                        spacing: 10
                        Caption {
                            objectName: "updateStatus"
                            Layout.fillWidth: true
                            color: news.found ? win.ink : win.secondary
                            text: news.phase === "checking" ? qsTr("Checking…")
                                : news.phase === "downloading" ? qsTr("Downloading HUM %1…").arg(news.next.version)
                                : news.found ? qsTr("HUM %1 is ready").arg(news.next.version)
                                : news.phase === "failed" ? qsTr("Could not check for updates.")
                                : qsTr("Installed: HUM %1").arg(Qt.application.version)
                        }
                        ActionButton {
                            objectName: "updateButton"
                            primary: news.found
                            enabled: news.phase !== "checking" && news.phase !== "downloading"
                            opacity: enabled ? 1 : 0.5
                            text: news.found ? qsTr("Update") : qsTr("Check now")
                            onClicked: backend.command(news.found ? "update" : "checkUpdate")
                        }
                    }
                }
                Tile {
                    id: keysTile; slot: 6; title: qsTr("Keyboard shortcuts")
                    // Only Hyprland and Windows let HUM choose its own shortcuts.
                    Caption {
                        Layout.fillWidth: true
                        visible: !prefs.canFollow
                        text: qsTr("Add these commands in your system's keyboard settings:")
                    }
                    Caption { text: expandKey.label }
                    PlainField {
                        objectName: "expandCommand"; visible: !prefs.canFollow
                        label: expandKey.label; readOnly: true; text: prefs.command + " expand"
                    }
                    KeyField {
                        id: expandKey; objectName: "expandKey"; visible: prefs.canFollow
                        label: qsTr("Expand / collapse"); text: win.initial.expandKey
                    }
                    Caption { text: toggleKey.label; Layout.topMargin: 4 }
                    PlainField {
                        objectName: "toggleCommand"; visible: !prefs.canFollow
                        label: toggleKey.label; readOnly: true; text: prefs.command + " toggle"
                    }
                    KeyField {
                        id: toggleKey; objectName: "toggleKey"; visible: prefs.canFollow
                        label: qsTr("Show / hide"); text: win.initial.toggleKey
                    }
                    Caption { text: likeKey.label; Layout.topMargin: 4 }
                    PlainField {
                        objectName: "likeCommand"; visible: !prefs.canFollow
                        label: likeKey.label; readOnly: true; text: prefs.command + " like"
                    }
                    KeyField {
                        id: likeKey; objectName: "likeKey"; visible: prefs.canFollow; optional: true
                        label: qsTr("Like the current song"); text: win.initial.likeKey
                    }
                    Caption {
                        Layout.fillWidth: true
                        visible: prefs.canFollow
                        text: win.windows ? qsTr("Type a combination, e.g. Ctrl+Alt+M.") : qsTr("Type a combination, e.g. Super+Shift+M.")
                    }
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
                : win.badKeys ? qsTr("Enter different shortcuts with a modifier and a letter, digit or F1–F24.")
                : win.conflict ? qsTr("This shortcut is already in use.")
                : win.failed ? qsTr("Could not save. Check file permissions.") : qsTr("Invalid settings")
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 10
            Layout.bottomMargin: 12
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
