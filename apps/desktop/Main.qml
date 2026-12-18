import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// Floating command bar and setup navigation adapted from Opensky's bar.html.
// See third_party/opensky/LICENSE. Session and Preferences own all application logic.
ApplicationWindow {
    id: root
    title: "HugLink"
    visible: true
    flags: Qt.Window | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
    color: "transparent"
    width: panel.active ? 450 : 418
    height: surface.implicitHeight + 16
    font.family: "Microsoft YaHei UI"
    font.pixelSize: 14
    readonly property var prefs: session.preferences
    function setup() { prefs.begin(); panel.active = true }
    function back() { panel.active = false; intent.forceActiveFocus() }
    Connections {
        target: session
        function onSubmitted() { session.ask(intent.text) }
        function onAccepted() { intent.clear() }
        function onSetupNeeded() { root.setup() }
    }
    Shortcut { sequence: "Escape"; enabled: panel.active; onActivated: root.back() }
    Shortcut { sequence: "Escape"; enabled: !panel.active && !session.active; onActivated: session.dismiss() }
    component Mark: Rectangle {
        implicitWidth: 30; implicitHeight: 30; radius: 9
        gradient: Gradient {
            GradientStop { position: 0; color: "#41bcff" }
            GradientStop { position: 1; color: "#234cf4" }
        }
        Rectangle { x: 7; y: 7; width: 4; height: 16; radius: 2; color: "white" }
        Rectangle { x: 19; y: 7; width: 4; height: 16; radius: 2; color: "white" }
        Rectangle { x: 9; y: 13; width: 12; height: 4; radius: 2; color: "white"; rotation: -22 }
        MouseArea { anchors.fill: parent; cursorShape: Qt.SizeAllCursor; onPressed: root.startSystemMove() }
    }
    component SmallButton: Button {
        id: btn
        flat: true
        implicitWidth: 34; implicitHeight: 34
        background: Rectangle { radius: 10; color: btn.hovered ? "#e8effb" : "transparent" }
        contentItem: Text { text: btn.text; font: btn.font; color: "#526581"; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
    }
    component Primary: Button {
        id: btn
        implicitHeight: 37; implicitWidth: 94
        background: Rectangle { radius: 11; color: btn.down ? "#1d54d6" : btn.hovered ? "#407fff" : "#286bfa" }
        contentItem: Text { text: btn.text; font: btn.font; color: "white"; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
    }
    component Hint: Text {
        Layout.fillWidth: true; font.pixelSize: 12; color: "#60728d"; wrapMode: Text.Wrap; textFormat: Text.PlainText
    }
    component Field: TextField {
        id: field
        Layout.fillWidth: true; implicitHeight: 40; leftPadding: 12; selectByMouse: true; color: "#172840"
        background: Rectangle { radius: 10; color: "#fcfdff"; border.color: field.activeFocus ? "#4c89ff" : "#d9e2ed" }
    }
    Rectangle {
        anchors.fill: surface; anchors.margins: -3; radius: 21; color: "#0b192f4e"
    }
    Rectangle {
        id: surface
        x: 8; y: 7; width: parent.width-16; radius: 18
        color: "#fafcff"; border.color: "#d6e1ef"
        implicitHeight: panel.active ? panel.height + 36 : chat.implicitHeight + 16
        ColumnLayout {
            id: chat
            visible: !panel.active
            x: 12; y: 8; width: parent.width-24; spacing: 7
            RowLayout {
                Layout.fillWidth: true; spacing: 10
                Mark {}
                ColumnLayout {
                    Layout.fillWidth: true; spacing: 0
                    TextField {
                        id: intent; objectName: "intent"
                        Layout.fillWidth: true; Layout.preferredHeight: 23
                        focus: true; enabled: !session.active; selectByMouse: true
                        placeholderText: session.active ? "正在执行…" : "问问 HugLink…"
                        color: "#122341"; placeholderTextColor: "#7385a1"; padding: 0
                        background: Item {}
                    }
                    RowLayout {
                        spacing: 5
                        Rectangle { width: 6; height: 6; radius: 3; color: session.active ? "#2477ff" : "#75859b" }
                        Text { text: prefs.label; Layout.fillWidth: true; elide: Text.ElideRight; color: "#526986"; font.pixelSize: 11; textFormat: Text.PlainText }
                    }
                }
                SmallButton {
                    id: gear; objectName: "gear"; enabled: !session.active; Accessible.name: "设置"
                    onClicked: root.setup()
                    contentItem: Item {
                        Rectangle { x: 1; y: 6; width: 18; height: 2; radius: 1; color: "#536989" }
                        Rectangle { x: 1; y: 14; width: 18; height: 2; radius: 1; color: "#536989" }
                        Rectangle { x: 11; y: 4; width: 6; height: 6; radius: 3; color: "#536989" }
                        Rectangle { x: 4; y: 12; width: 6; height: 6; radius: 3; color: "#536989" }
                    }
                }
                Button {
                    id: send; objectName: "send"; implicitWidth: 35; implicitHeight: 35
                    Accessible.name: session.active ? (session.awaitingApproval ? "批准" : "停止") : "发送"
                    onClicked: session.active ? (session.awaitingApproval ? session.confirm() : session.cancel()) : session.ask(intent.text)
                    background: Rectangle { radius: 18; color: session.active ? (session.awaitingApproval ? "#2a9b69" : "#d74658") : send.hovered ? "#1658e6" : "#296eff" }
                    contentItem: Text { text: session.active ? (session.awaitingApproval ? "✓" : "■") : "↑"; color: "white"; font.pixelSize: 21; font.bold: true; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                }
            }
            Rectangle { visible: session.status.length > 0; Layout.fillWidth: true; height: 1; color: "#e2eaf4" }
            Image { source: session.previewUrl; cache: false; visible: status === Image.Ready; Layout.alignment: Qt.AlignHCenter; Layout.maximumWidth: 368; fillMode: Image.PreserveAspectFit }
            RowLayout {
                visible: session.status.length > 0; Layout.fillWidth: true
                ScrollView {
                    Layout.fillWidth: true; Layout.preferredHeight: Math.min(reply.implicitHeight,220); clip: true
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                    TextEdit {
                        id: reply; text: session.status; readOnly: true; selectByMouse: true; textFormat: TextEdit.PlainText
                        wrapMode: TextEdit.Wrap; color: "#233b5b"; font.pixelSize: 13; rightPadding: 10
                    }
                }
                SmallButton { visible: !session.active; text: "×"; font.pixelSize: 20; onClicked: session.dismiss() }
            }
            SmallButton { visible: session.hasResults && !session.active; text: "打开结果文件夹 ↗"; implicitWidth: 142; onClicked: session.openResults() }
        }
        Loader {
            id: panel; active: false; x: 20; y: 18; width: parent.width-40
            sourceComponent: setupPage
        }
    }
    Component {
        id: setupPage
        ColumnLayout {
            spacing: 16
            RowLayout {
                spacing: 12; Layout.fillWidth: true
                Mark {}
                ColumnLayout {
                    spacing: 1; Layout.fillWidth: true
                    Label { text: "HugLink 设置"; font.pixelSize: 19; font.bold: true; color: "#13253f" }
                    Hint { text: "管理连接和桌面访问权限。" }
                }
                SmallButton { text: "×"; font.pixelSize: 22; onClicked: root.back() }
            }
            Rectangle {
                Layout.fillWidth: true; implicitHeight: 40; radius: 12; color: "#e5ebf3"
                RowLayout {
                    anchors.fill: parent; anchors.margins: 3; spacing: 2
                    ButtonGroup { id: tabs }
                    Repeater {
                        model: ["连接", "权限", "偏好设置"]
                        Button {
                            id: tab; required property int index; required property string modelData
                            Layout.fillWidth: true; Layout.fillHeight: true; checkable: true; checked: index === 0
                            ButtonGroup.group: tabs
                            background: Rectangle { radius: 10; color: tab.checked ? "#ffffff" : "transparent" }
                            contentItem: Text { text: tab.modelData; font.pixelSize: 13; font.bold: tab.checked; color: tab.checked ? "#1c3354" : "#657892"; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                        }
                    }
                }
            }
            StackLayout {
                Layout.fillWidth: true; currentIndex: tabs.checkedButton ? tabs.checkedButton.index : 0
                ColumnLayout {
                    spacing: 10
                    Label { text: "服务商"; font.bold: true; color: "#19304e" }
                    ComboBox {
                        id: provider; objectName: "provider"; Layout.fillWidth: true; implicitHeight: 40
                        model: ["Ollama 本地", "OpenAI 兼容", "DeepSeek API"]; currentIndex: prefs.index
                        onActivated: (index) => prefs.choose(index)
                        background: Rectangle { color: "#fcfdff"; border.color: "#d9e2ed"; radius: 10 }
                    }
                    Label { text: "接口地址"; visible: prefs.custom; font.bold: true }
                    Field { id: url; objectName: "endpoint"; visible: prefs.custom; text: prefs.endpoint }
                    Label { text: "模型"; font.bold: true; color: "#19304e" }
                    Field { id: modelId; objectName: "modelId"; readOnly: !prefs.custom; text: prefs.model; placeholderText: "填写支持视觉的模型名称" }
                    Label { text: "API 密钥"; visible: prefs.remote; font.bold: true; color: "#19304e" }
                    RowLayout {
                        visible: prefs.remote
                        Hint { text: prefs.keySaved ? "已保存到 Windows 凭据管理器" : "未保存密钥" }
                        SmallButton { implicitWidth: 96; text: prefs.keySaved ? "更换密钥" : "配置密钥"; onClicked: prefs.configureKey(url.text) }
                    }
                    Hint { text: "每条消息都发给所选模型。需要电脑操作时，请在权限页开启。" }
                }
                ColumnLayout {
                    spacing: 10
                    CheckBox { id: desktop; objectName: "desktop"; text: "允许通过对话操作电脑"; checked: prefs.desktop }
                    Hint { text: "涉及桌面时，向所选模型发送上一个前台窗口的标题、截图和控件摘要。明确要求切换的应用也会被读取。勿选择敏感窗口。" }
                    CheckBox { id: primary; objectName: "primary"; enabled: desktop.checked; text: "主屏控制 · 允许跨窗口键鼠和整屏发图"; checked: prefs.primary }
                    Hint { text: "开启后坐标从主屏左上角起算。视觉任务会发送整张主屏，包括其他窗口和通知；任务运行时可随时点停止。" }
                    CheckBox { id: firstFrame; objectName: "firstFrame"; visible: primary.checked; enabled: desktop.checked; text: "首轮发图 · 原生工具调用"; checked: prefs.firstFrame }
                    Hint { visible: primary.checked; text: "开启后每条消息（包括普通问答）都附带完整主屏截图。附带可见控件名称及位置。模型须支持视觉和工具调用。" }
                    ComboBox { id: accessMode; enabled: desktop.checked; Layout.fillWidth: true; model: ["请求审批", "完全访问"]; currentIndex: prefs.accessMode }
                    Hint { text: accessMode.currentIndex === 0 ? "每项电脑操作执行前都会等待你批准。任务运行时可随时点停止。" : "模型可直接执行电脑操作，无需逐项批准。任务运行时可随时点停止。" }
                    CheckBox { id: selection; enabled: desktop.checked; visible: session.nativeFeatures; checked: prefs.selection; text: "允许发送 Microsoft Office 选区" }
                    Hint { visible: session.nativeFeatures; text: "选区可能包含屏幕以外的文字或单元格。" }
                    Item { Layout.fillHeight: true }
                }
                ColumnLayout {
                    CheckBox { id: openFiles; objectName: "autoOpen"; checked: prefs.openFiles; text: "生成后打开文档和表格" }
                    CheckBox { id: gpu; checked: prefs.gpu; visible: session.nativeFeatures; text: "使用 GPU 采集应用窗口" }
                    Hint { text: "生成的文件保存在“文档 / HugLink”。对话只在本次运行中保留最近四轮，不保存截图。" }
                    SmallButton { implicitWidth: 126; text: "清除对话记忆"; onClicked: session.clearChat() }
                    Item { Layout.fillHeight: true }
                }
            }
            Hint { text: prefs.feedback; visible: prefs.feedback.length > 0 }
            Rectangle { Layout.fillWidth: true; height: 1; color: "#dde6f1" }
            RowLayout {
                SmallButton { text: "退出"; implicitWidth: 54; onClicked: Qt.quit() }
                Item { Layout.fillWidth: true }
                SmallButton { text: "取消"; implicitWidth: 58; onClicked: root.back() }
                Primary {
                    objectName: "save"; text: "保存更改"
                    onClicked: if (prefs.save(url.text,modelId.text,desktop.checked,accessMode.currentIndex===1,openFiles.checked,gpu.checked,selection.checked,primary.checked,firstFrame.checked)) root.back()
                }
            }
        }
    }
}
