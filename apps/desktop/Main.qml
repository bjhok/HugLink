import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// Floating command bar and setup navigation adapted from Opensky's bar.html.
// See third_party/opensky/LICENSE. Session and Preferences own all application logic.
ApplicationWindow {
    id: root
    title: "HugLink"
    visible: true
    flags: Qt.Window | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
    color: "transparent"
    font.family: "Microsoft YaHei UI"
    font.pixelSize: 14
    readonly property var prefs: session.preferences
    readonly property bool needsUser: session.paused || session.awaitingApproval
    readonly property color ink: "#182943"
    readonly property color muted: "#526784"
    readonly property color accent: "#335de5"
    readonly property color line: "#dce5f2"
    readonly property var monitor: screen ? session.monitor(root) : null
    readonly property rect work: monitor ? monitor.availableGeometry : Qt.rect(0,0,1024,768)
    width: Math.min(panel.active ? 508 : 478, work.width)
    height: panel.active ? Math.min(624, work.height) : chat.implicitHeight + 40
    // Expanding near the taskbar must not put the last lines or Save off screen.
    function keepInView() {
        if (!visible || visibility === Window.Minimized) return
        x = Math.max(work.x, Math.min(x, work.x + work.width - width))
        y = Math.max(work.y, Math.min(y, work.y + work.height - height))
    }
    onHeightChanged: Qt.callLater(keepInView)
    onWidthChanged: Qt.callLater(keepInView)
    onWorkChanged: Qt.callLater(keepInView)
    function setup() { prefs.begin(); panel.active = true }
    function back() { panel.active = false; intent.forceActiveFocus() }
    Connections {
        target: session
        function onSubmitted() { session.ask(intent.text) }
        function onAccepted() { intent.clear() }
        function onSetupNeeded() { root.setup() }
    }
    Shortcut { sequence: "Escape"; enabled: !panel.active && session.active; onActivated: session.cancel() }
    Shortcut { sequence: "Escape"; enabled: panel.active; onActivated: root.back() }
    Shortcut { sequence: "Escape"; enabled: !panel.active && !session.active; onActivated: session.dismiss() }

    component Mark: Rectangle {
        implicitWidth: 38; implicitHeight: 38; radius: 13
        gradient: Gradient {
            GradientStop { position: 0; color: "#55afff" }
            GradientStop { position: 0.62; color: "#3667ec" }
            GradientStop { position: 1; color: "#4b4cdb" }
        }
        Rectangle { x: 9; y: 9; width: 5; height: 20; radius: 3; color: "white" }
        Rectangle { x: 24; y: 9; width: 5; height: 20; radius: 3; color: "white" }
        Rectangle { x: 11; y: 17; width: 16; height: 5; radius: 3; color: "white"; rotation: -23 }
        MouseArea {
            anchors.fill: parent; cursorShape: Qt.SizeAllCursor
            onPressed: root.startSystemMove()
        }
    }
    component ActionButton: Button {
        id: btn
        property bool primary: false
        property color tint: root.accent
        property string hint: ""
        implicitHeight: 36; implicitWidth: Math.max(34, implicitContentWidth + 24)
        padding: 0; font.pixelSize: 13; font.weight: Font.DemiBold
        opacity: enabled ? 1 : 0.5
        ToolTip.visible: hovered && hint !== ""
        ToolTip.text: hint; ToolTip.delay: 600
        background: Rectangle {
            radius: 11
            color: btn.primary ? (btn.down ? Qt.darker(btn.tint,1.15) : btn.hovered ? Qt.lighter(btn.tint,1.12) : btn.tint)
                               : btn.down ? "#dce7fb" : btn.hovered ? "#e9effc" : "transparent"
            border.color: btn.visualFocus ? "#82b2ff" : "transparent"
            Behavior on color { ColorAnimation { duration: 100 } }
        }
        contentItem: Text {
            text: btn.text; font: btn.font; color: btn.primary ? "white" : btn.tint
            horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
        }
    }
    component CloseButton: ActionButton {
        implicitWidth: 30; implicitHeight: 30
        contentItem: Item {
            Repeater {
                model: 2
                Rectangle {
                    required property int index
                    anchors.centerIn: parent; width: 14; height: 2; radius: 1
                    color: root.muted; rotation: index ? 45 : -45
                }
            }
        }
    }
    component PaneScroll: Flickable {
        clip: true; boundsBehavior: Flickable.StopAtBounds
        flickableDirection: Flickable.VerticalFlick
        contentWidth: width
        ScrollBar.vertical: ScrollBar {
            width: 8; policy: size < 1 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
            contentItem: Rectangle { radius: 3; color: parent.pressed ? root.accent : "#a9bbd6" }
        }
    }
    Rectangle {
        anchors.fill: surface; anchors.margins: -5
        radius: 26; color: "#0b18365a"
    }
    Rectangle { anchors.fill: surface; anchors.margins: -2; radius: 23; color: "#1618365a" }
    Rectangle {
        id: surface
        anchors.fill: parent; anchors.margins: 8; radius: 21
        color: "#ffffff"; border.color: intent.activeFocus && !panel.active ? "#a9c6ff" : root.line
        ColumnLayout {
            id: chat
            visible: !panel.active
            x: 14; y: 12; width: parent.width - 28; spacing: 12
            RowLayout {
                id: composer; Layout.fillWidth: true; spacing: 11
                Mark {}
                ColumnLayout {
                    Layout.fillWidth: true; Layout.minimumWidth: 0; spacing: 3
                    PaneScroll {
                        id: editor
                        objectName: "editorScroll"
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.min(contentHeight, Math.min(118,root.work.height*0.21))
                        contentHeight: intent.height
                        function revealCursor() {
                            const r = intent.cursorRectangle
                            contentY = Math.max(0, Math.min(contentHeight-height,
                                Math.min(r.y, Math.max(contentY,r.y+r.height-height+2))))
                        }
                        TextEdit {
                            id: intent; objectName: "intent"
                            width: Math.max(1,editor.width-10); height: Math.max(24,contentHeight+4)
                            focus: true; enabled: !session.active; selectByMouse: true
                            textFormat: TextEdit.PlainText; wrapMode: TextEdit.Wrap
                            font.family: root.font.family; font.pixelSize: 16
                            color: root.ink; selectionColor: root.accent; topPadding: 1
                            onCursorRectangleChanged: Qt.callLater(editor.revealCursor)
                            Text {
                                visible: !intent.length && !intent.preeditText
                                anchors.verticalCenter: parent.verticalCenter
                                text: session.active ? (session.paused ? "任务已暂停" : session.awaitingApproval ? "请确认操作" : "正在处理…") : "问问 HugLink…"
                                color: "#637693"; font: intent.font
                            }
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true; spacing: 6
                        Rectangle { implicitWidth: 7; implicitHeight: 7; radius: 4; color: root.needsUser ? "#d8871b" : session.active ? "#159e91" : "#6289f4" }
                        Text {
                            id: modelLabel; objectName: "modelLabel"
                            Layout.fillWidth: true; Layout.minimumWidth: 0
                            text: session.screenStatus || prefs.label; color: root.muted; font.pixelSize: 12; textFormat: Text.PlainText
                            wrapMode: Text.Wrap; maximumLineCount: 2; elide: Text.ElideRight
                            HoverHandler { id: modelHover }
                            ToolTip.visible: modelHover.hovered && truncated
                            ToolTip.text: text
                        }
                    }
                }
                ActionButton {
                    id: gear; objectName: "gear"; visible: !session.active
                    implicitWidth: 32; hint: "设置"; Accessible.name: hint
                    onClicked: root.setup()
                    contentItem: Item {
                        Repeater {
                            model: 2
                            Rectangle {
                                required property int index
                                x: 6; y: 12 + index * 10; width: 20; height: 2; radius: 1; color: root.muted
                                Rectangle { x: parent.index ? 3 : 11; y: -2; width: 6; height: 6; radius: 3; color: root.muted }
                            }
                        }
                    }
                }
                ActionButton {
                    id: pauseButton; objectName: "pause"; visible: session.canPause
                    text: "暂停"; hint: "暂停采集和操作，接管主屏"; Accessible.name: hint
                    onClicked: session.pause()
                }
                ActionButton {
                    id: stop; objectName: "stop"; visible: session.active
                    text: session.stopHotkey ? "停止 " + session.stopHotkey : "停止"
                    hint: session.stopHotkey ? "按 " + session.stopHotkey + " 可全局停止" : "停止当前任务"
                    tint: "#bf3949"; onClicked: session.cancel()
                    background: Rectangle { radius: 11; color: stop.hovered ? "#ffdce1" : "#fff0f2" }
                }
                ActionButton {
                    id: send; objectName: "send"; primary: true
                    visible: !session.active || root.needsUser
                    implicitWidth: root.needsUser ? 64 : 38; implicitHeight: 38
                    hint: session.paused ? "继续当前任务" : session.awaitingApproval ? "批准本次操作" : "发送 (Enter)"; Accessible.name: hint
                    onClicked: session.paused ? session.resume() : session.awaitingApproval ? session.confirm() : session.ask(intent.text)
                    contentItem: Item {
                        Item {
                            anchors.centerIn: parent; visible: !root.needsUser
                            Rectangle { x: -1; y: -8; width: 2; height: 17; radius: 1; color: "white" }
                            Repeater {
                                model: 2
                                Rectangle {
                                    required property int index
                                    x: index ? -1 : -9; y: -6; width: 10; height: 2; radius: 1; color: "white"; rotation: index ? 45 : -45
                                }
                            }
                        }
                        Text { visible: root.needsUser; anchors.centerIn: parent; text: session.paused ? "继续" : "批准"; color: "white"; font: send.font }
                    }
                }
            }
            Rectangle {
                id: response
                visible: session.status.length > 0; Layout.fillWidth: true
                implicitHeight: body.implicitHeight + 18
                color: root.needsUser ? "#fff8ea" : "#f3f7fe"; radius: 14
                ColumnLayout {
                    id: body; x: 12; y: 7; width: parent.width - 24; spacing: 5
                    RowLayout {
                        Layout.fillWidth: true; spacing: 3
                        Rectangle { implicitWidth: 3; implicitHeight: 13; radius: 2; color: root.needsUser ? "#d8871b" : root.accent }
                        Text {
                            Layout.leftMargin: 5; font.pixelSize: 13; font.bold: true; color: root.ink
                            text: session.paused ? "等待你处理" : session.awaitingApproval ? "等待批准" : session.active ? "任务进度" : "HugLink"
                        }
                        Item { Layout.fillWidth: true }
                        ActionButton {
                            visible: session.hasResults && !session.active; text: "打开文件夹"; implicitHeight: 30
                            onClicked: session.openResults()
                        }
                        ActionButton {
                            text: copied.running ? "已复制" : "复制"; implicitHeight: 30; implicitWidth: 58
                            onClicked: { reply.selectAll(); reply.copy(); reply.deselect(); copied.restart() }
                            Timer { id: copied; interval: 1400 }
                        }
                        CloseButton { visible: !session.active; Accessible.name: "收起回复"; onClicked: session.dismiss() }
                    }
                    Image {
                        id: preview; source: session.previewUrl; cache: false; visible: status === Image.Ready
                        Layout.alignment: Qt.AlignHCenter; Layout.maximumWidth: body.width
                        Layout.maximumHeight: root.work.height * 0.18; fillMode: Image.PreserveAspectFit
                    }
                    PaneScroll {
                        id: reading; objectName: "replyScroll"; Layout.fillWidth: true
                        readonly property real room: root.work.height - composer.height - 125 - (preview.visible ? preview.height+5 : 0)
                        Layout.preferredHeight: Math.max(24, Math.min(contentHeight, 320, room))
                        contentHeight: reply.height
                        TextEdit {
                            id: reply; objectName: "reply"; width: Math.max(1,reading.width-12); height: contentHeight+5
                            text: session.status; readOnly: true; selectByMouse: true; textFormat: TextEdit.PlainText
                            wrapMode: TextEdit.Wrap; color: root.ink; font.family: root.font.family; font.pixelSize: 15
                            selectionColor: root.accent; topPadding: 1
                            onTextChanged: { copied.stop(); reading.contentY = 0 }
                        }
                    }
                }
            }
        }
        Loader {
            id: panel; active: false; anchors.fill: parent; anchors.margins: 20
            sourceComponent: setupPage
        }
    }

    component Hint: Text {
        Layout.fillWidth: true; Layout.minimumWidth: 0
        font.pixelSize: 13; color: root.muted; wrapMode: Text.Wrap; textFormat: Text.PlainText
        lineHeight: 1.2
    }
    component Heading: Hint {
        font.bold: true; font.pixelSize: 14; color: root.ink
    }
    component Field: TextField {
        id: field
        Layout.fillWidth: true; Layout.minimumWidth: 0; implicitHeight: 42
        horizontalAlignment: TextInput.AlignLeft; leftPadding: 12; rightPadding: 12
        selectByMouse: true; color: root.ink; selectionColor: root.accent
        background: Rectangle {
            radius: 10; color: field.readOnly ? "#f3f6fc" : "white"
            border.color: field.activeFocus ? root.accent : root.line
        }
    }
    component Picker: ComboBox {
        id: pick
        Layout.fillWidth: true; implicitHeight: 42; leftPadding: 12
        opacity: enabled ? 1 : 0.5
        background: Rectangle { radius: 10; color: "white"; border.color: pick.activeFocus ? root.accent : root.line }
    }
    component Option: Switch {
        id: option
        Layout.fillWidth: true; Layout.minimumWidth: 0
        property string detail: ""
        padding: 0; verticalPadding: 5; spacing: 12
        indicator: Rectangle {
            x: option.width - width; y: 6
            implicitWidth: 38; implicitHeight: 22; radius: 11
            color: option.checked ? root.accent : "#a7b6cb"
            border.color: option.visualFocus ? root.ink : "transparent"
            Rectangle {
                width: 16; height: 16; radius: 8; color: "white"; y: 3; x: option.checked ? 19 : 3
                Behavior on x { NumberAnimation { duration: 120 } }
            }
        }
        contentItem: Column {
            spacing: 5
            Text {
                width: Math.max(1,parent.width-50); text: option.text; color: root.ink
                font.pixelSize: 14; font.bold: true; wrapMode: Text.Wrap
            }
            Text {
                width: Math.max(1,parent.width-50); text: option.detail; visible: text.length > 0
                font.pixelSize: 13; color: root.muted; lineHeight: 1.2; wrapMode: Text.Wrap
            }
        }
        background: Item {}
        opacity: enabled ? 1 : 0.58
    }
    component Rule: Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: root.line }
    Component {
        id: setupPage
        ColumnLayout {
            spacing: 14
            RowLayout {
                spacing: 12; Layout.fillWidth: true
                Mark {}
                Text { Layout.fillWidth: true; text: "HugLink 设置"; font.pixelSize: 19; font.bold: true; color: root.ink }
                CloseButton { Accessible.name: "关闭设置"; onClicked: root.back() }
            }
            Rectangle {
                Layout.fillWidth: true; implicitHeight: 42; radius: 13; color: "#edf2fa"
                RowLayout {
                    anchors.fill: parent; anchors.margins: 4; spacing: 2
                    ButtonGroup { id: tabs }
                    Repeater {
                        model: ["连接", "权限", "偏好设置"]
                        Button {
                            id: tab; required property int index; required property string modelData
                            objectName: "tab"+index; Accessible.name: modelData
                            Layout.fillWidth: true; Layout.preferredWidth: 1; Layout.fillHeight: true
                            checkable: true; checked: index === 0; ButtonGroup.group: tabs
                            background: Rectangle { radius: 10; color: tab.checked ? "white" : tab.hovered ? "#e2eafa" : "transparent" }
                            contentItem: Text {
                                text: tab.modelData; font.pixelSize: 14; font.bold: tab.checked
                                color: tab.checked ? root.accent : root.muted
                                horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                            }
                        }
                    }
                }
            }
            PaneScroll {
                id: pages; objectName: "settingsScroll"
                Layout.fillWidth: true; Layout.fillHeight: true; Layout.minimumHeight: 0
                readonly property int page: tabs.checkedButton ? tabs.checkedButton.index : 0
                onPageChanged: contentY = 0
                contentHeight: form.implicitHeight + 8
                Column {
                    id: form; x: 2; y: 4; width: Math.max(1,pages.width-14); spacing: 12
                    ColumnLayout {
                        visible: pages.page === 0; width: form.width; spacing: 10
                        Heading { text: "服务商" }
                        Picker {
                            id: provider; objectName: "provider"; Accessible.name: "服务商"
                            model: ["Ollama 本地", "OpenAI 兼容", "DeepSeek API"]; currentIndex: prefs.index
                            onActivated: (index) => prefs.choose(index)
                        }
                        Heading { text: "接口地址"; visible: prefs.custom }
                        Field { id: url; objectName: "endpoint"; visible: prefs.custom; text: prefs.endpoint; Accessible.name: "接口地址" }
                        Heading { text: "模型" }
                        Field {
                            id: modelId; objectName: "modelId"; readOnly: !prefs.custom; text: prefs.model
                            placeholderText: "填写支持视觉的模型名称"; Accessible.name: "模型"
                        }
                        Rectangle {
                            visible: prefs.remote; Layout.fillWidth: true; radius: 12; color: "#f3f7fe"
                            implicitHeight: credentials.implicitHeight + 24
                            RowLayout {
                                id: credentials; x: 12; y: 12; width: parent.width-24; spacing: 8
                                ColumnLayout {
                                    Layout.fillWidth: true; spacing: 3
                                    Heading { text: "API 密钥" }
                                    Hint { text: prefs.keySaved ? "已保存到 Windows 凭据管理器" : "尚未保存密钥" }
                                }
                                ActionButton { text: prefs.keySaved ? "更换密钥" : "配置密钥"; onClicked: prefs.configureKey(url.text) }
                            }
                        }
                        Hint { text: "消息将发送至所选模型。需要操作电脑时，请在「权限」中开启桌面访问。" }
                    }
                    ColumnLayout {
                        visible: pages.page === 1; width: form.width; spacing: 11
                        Option {
                            id: desktop; objectName: "desktop"; text: "允许通过对话操作电脑"; checked: prefs.desktop
                            detail: "默认只发送目标窗口的截图、标题和控件摘要。每次执行一步，再截图核对。可按要求切换窗口，请避开敏感内容。"
                        }
                        Rule {}
                        Option {
                            id: primary; objectName: "primary"; enabled: desktop.checked; checked: prefs.primary
                            text: "主屏控制"; detail: "允许跨窗口操作鼠标和键盘，并发送整张主屏截图，包括其他窗口和通知。"
                        }
                        Heading { visible: captureMode.visible; text: "主屏观察方式" }
                        Picker {
                            id: captureMode; objectName: "captureMode"; Accessible.name: "主屏观察方式"
                            visible: desktop.checked && primary.checked
                            model: ["按需截图", "本地实时 · 变化抽帧"]
                            currentIndex: prefs.liveScreen ? 1 : 0
                        }
                        Hint {
                            visible: captureMode.visible
                            text: captureMode.currentIndex === 1
                                ? "本地每秒最多采样 5 次。画面变化稳定或等待超时后发一张新截图，不上传整段视频。"
                                : "每张截图只执行一步，随后重新截图。看不清时可局部放大，放大本身不会点击。"
                        }
                        Option {
                            id: controlHints; objectName: "controlHints"; visible: captureMode.visible; checked: prefs.controlHints
                            text: "可见控件辅助定位"
                            detail: "主屏观察时附带当前窗口可见按钮、链接和选项的名称、位置及选中状态，便于精确点击。不会开启首轮发图。"
                        }
                        Option {
                            id: verifyClicks; objectName: "verifyClicks"; visible: captureMode.visible; checked: prefs.verifyClicks
                            text: "额外模型落点复核"
                            detail: "开启后，完全访问下每次主屏点击（包括按控件编号点击）都会额外发图核对任务和落点，未通过就重新观察。"
                        }
                        Heading { visible: captureMode.visible; text: "主屏指针速度" }
                        Picker {
                            id: pointerSpeed; objectName: "pointerSpeed"; Accessible.name: "主屏指针速度"
                            visible: captureMode.visible; currentIndex: prefs.pointerSpeed
                            model: ["慢速 · 便于跟随", "平衡 · 点击直达，悬停平滑", "快速 · 直接到达"]
                        }
                        Option {
                            id: firstFrame; objectName: "firstFrame"; visible: desktop.checked && primary.checked; enabled: desktop.checked; checked: prefs.firstFrame
                            text: "首轮发图 · 原生工具调用"; detail: "每条消息（包括普通问答）均发送整张主屏截图和可见控件信息。需模型支持视觉和工具调用。"
                        }
                        Rule {}
                        Heading { text: "执行方式" }
                        Picker {
                            id: accessMode; enabled: desktop.checked; model: ["请求审批", "完全访问"]
                            currentIndex: prefs.accessMode; Accessible.name: "执行方式"
                        }
                        Hint { text: accessMode.currentIndex === 0 ? "每项操作都需要你先批准。" : "模型无需逐项批准即可操作电脑。可随时点击停止。" }
                        RowLayout {
                            Layout.fillWidth: true
                            Heading { text: "任务时长（分钟）" }
                            SpinBox {
                                id: taskMinutes; objectName: "taskMinutes"; Accessible.name: "任务时长（分钟）"
                                from: 1; to: 1440; editable: true; value: prefs.taskMinutes
                                Layout.preferredWidth: 140
                            }
                        }
                        Hint { text: "默认 15 分钟，可设 1～1440 分钟。到时暂停，点「继续」可再运行同样时长。手动暂停不计时。" }
                        Option {
                            id: selection; enabled: desktop.checked; visible: session.nativeFeatures; checked: prefs.selection
                            text: "允许发送 Microsoft Office 选区"; detail: "选区可能包含屏幕以外的文字或单元格。"
                        }
                    }
                    ColumnLayout {
                        visible: pages.page === 2; width: form.width; spacing: 14
                        Option {
                            id: openFiles; objectName: "autoOpen"; checked: prefs.openFiles
                            text: "生成后打开文档和表格"; detail: "文件保存在「文档 / HugLink」。"
                        }
                        Option { id: gpu; checked: prefs.gpu; visible: session.nativeFeatures; text: "使用 GPU 采集应用窗口" }
                        Rule {}
                        Heading { text: "对话记忆" }
                        Hint { text: "仅在本次运行中保留最近四轮对话，不保存截图。" }
                        ActionButton { text: "清除对话记忆"; onClicked: session.clearChat() }
                    }
                }
            }
            Hint { text: prefs.feedback; visible: prefs.feedback.length > 0; color: "#9c4c24" }
            Rule {}
            RowLayout {
                Layout.fillWidth: true; spacing: 6
                ActionButton { text: "退出"; tint: root.muted; onClicked: Qt.quit() }
                Item { Layout.fillWidth: true }
                ActionButton { text: "取消"; tint: root.muted; onClicked: root.back() }
                ActionButton {
                    objectName: "save"; text: "保存更改"; primary: true; implicitWidth: 104
                    onClicked: if (prefs.save(url.text,modelId.text,desktop.checked,accessMode.currentIndex===1,openFiles.checked,gpu.checked,selection.checked,primary.checked,firstFrame.checked,captureMode.currentIndex===1,pointerSpeed.currentIndex,controlHints.checked,verifyClicks.checked,taskMinutes.value)) root.back()
                }
            }
        }
    }
}
