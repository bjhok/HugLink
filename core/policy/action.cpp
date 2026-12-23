#include "action.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>
#include <QHash>

namespace hug {
bool validInputText(const QString &text) {
    if (text.isEmpty() || text.size()>2000 || !text.isValidUtf16()) return false;
    for (const auto cp:text.toUcs4()) {
        if (!QChar::isPrint(cp) || QChar::category(cp)==QChar::Separator_Line ||
            QChar::category(cp)==QChar::Separator_Paragraph) return false;
    }
    return true;
}
static QString modifierName(const QString &name) {
    auto part=name.trimmed().toLower();
    if (part.endsWith("_l") || part.endsWith("_r")) part.chop(2);
    if (part=="primary" || part=="control") return "ctrl";
    if (part=="ctrl" || part=="shift" || part=="alt") return part;
    return {};
}
QString normalizeChord(const QString &text) {
    if (text.isEmpty() || text.size()>64) return {};
    auto chord=text.toLower().trimmed();
    const auto separator=chord.indexOf('+');
    if (separator>0 && modifierName(chord.left(separator))=="ctrl") chord.replace(0,separator,"ctrl");
    if (chord=="ctrl++" || chord=="ctrl+=") return "ctrl+=";
    if (chord=="ctrl+-") return chord;
    auto parts=chord.split('+');
    auto key=parts.takeLast().trimmed();
    static const QHash<QString,QString> aliases{
        {"return","enter"},{"esc","escape"},{"del","delete"},{"ins","insert"},{"pgdn","pagedown"},{"pgup","pageup"},
        {"回车","enter"},{"回车键","enter"},{"空格","space"},{"空格键","space"},{"退格","backspace"},{"删除","delete"},
        {"上","up"},{"下","down"},{"左","left"},{"右","right"}};
    key=aliases.value(key,key);
    static const QRegularExpression mainKey(QStringLiteral(
        "^(?:[a-z0-9]|f(?:[1-9]|1[0-9]|2[0-4])|enter|tab|escape|space|backspace|delete|insert|home|end|pageup|pagedown|left|right|up|down)$"));
    if (!mainKey.match(key).hasMatch() || key=="f8" || key=="f9") return {};
    static const QStringList modifiers{"ctrl","alt","shift"};
    QStringList result;
    for (auto &part:parts) {
        part=modifierName(part);
        if (!modifiers.contains(part) || parts.count(part)>1) return {};
    }
    const bool alt=parts.contains("alt"), ctrl=parts.contains("ctrl");
    if ((alt && (key=="tab" || key=="escape" || key=="f4" || key=="space")) ||
        (ctrl && (key=="escape" || (alt && key=="delete")))) return {};
    for (const auto &modifier:modifiers) if (parts.contains(modifier)) result << modifier;
    if (result.size()!=parts.size()) return {};
    result << key;
    return result.join('+');
}
QString Action::preview() const {
    switch (kind) {
    case Kind::CopyRegion: return QStringLiteral("将预览中的截图复制到剪贴板，覆盖原内容");
    case Kind::Move: return QStringLiteral("移动鼠标至 (%1, %2)").arg(point.x()).arg(point.y());
    case Kind::DoubleClick: return QStringLiteral("双击 (%1, %2)").arg(point.x()).arg(point.y());
    case Kind::RightClick: return QStringLiteral("右键单击 (%1, %2)").arg(point.x()).arg(point.y());
    case Kind::Click: return QStringLiteral("单击客户区 (%1, %2)").arg(point.x()).arg(point.y());
    case Kind::Type: return QStringLiteral("输入「%1」").arg(text);
    case Kind::Done: return QStringLiteral("模型建议结束，请人工核对结果");
    case Kind::Scroll: return QStringLiteral("在 (%1, %2) 滚动 %3 格（正数向下）").arg(point.x()).arg(point.y()).arg(amount);
    case Kind::Drag: return QStringLiteral("拖拽 (%1, %2) → (%3, %4)").arg(point.x()).arg(point.y()).arg(end.x()).arg(end.y());
    case Kind::Press: return QStringLiteral("按键 %1").arg(text.toUpper());
    case Kind::Node: return QStringLiteral("控件 #%1").arg(amount);
    case Kind::Find: return QStringLiteral("查找控件 %1").arg(text);
    case Kind::Switch: return QStringLiteral("切换到窗口 %1").arg(amount);
    }
    return {};
}

std::optional<Action> parseAction(const QByteArray &json, QSize client, bool pixels) {
    if (json.size() > 16384 || client.isEmpty()) return {};
    auto obj = QJsonDocument::fromJson(json).object();
    const auto name = obj.value("action").toString();
    QString note;
    if ((name == "switch" || name == "scroll") && obj.contains("note")) {
        note = obj.take("note").toString();
        if (note.isEmpty() || note.size() > 512) return {};
        for (auto c : note) if (!c.isPrint()) return {};
    }
    if (name == "done" && obj.size() == 1) return Action{Kind::Done};
    if (name=="press" && obj.size()==2 && obj.contains("keys")) {
        const auto keys=obj.take("keys").toArray();
        if (keys.isEmpty() || keys.size()>4) return {};
        if (keys.size()==1) obj["text"]=keys.first();
        else {
            QStringList modifiers;
            QString main;
            for (const auto &item:keys) {
                const auto part=item.toString().trimmed().toLower();
                if (part.isEmpty() || (part.contains('+') && part!="+")) return {};
                const auto modifier=modifierName(part);
                if (!modifier.isEmpty()) modifiers.append(modifier);
                else if (main.isEmpty()) main=part;
                else return {};
            }
            if (main.isEmpty()) return {};
            modifiers.append(main);
            obj["text"]=modifiers.join('+');
        }
    }
    if ((name == "type" || name == "find" || name == "press") && obj.size() == 2) {
        const auto text = obj.value("text").toString();
        if (text.trimmed().isEmpty()) return {};
        if (name=="type") {
            if (!validInputText(text)) return {};
            return Action{Kind::Type,{},text};
        }
        if (text.size()>64) return {};
        for (auto c : text)
            if (!c.isPrint() || c.category() == QChar::Separator_Line || c.category() == QChar::Separator_Paragraph)
                return {};
        if (name == "press") {
            const auto key=normalizeChord(text);
            if (key.isEmpty()) return {};
            return Action{Kind::Press, {}, key};
        }
        return Action{Kind::Find, {}, text};
    }
    if ((name == "node" || name == "switch") && obj.size() == 2) {
        const int id = obj.value("id").toInt(-1);
        if (id < 1 || id > (name == "switch" ? 2 : 4096)) return {};
        return Action{name == "node" ? Kind::Node : Kind::Switch, {}, note, {}, id};
    }
    auto position = [&](const char *keyX, const char *keyY) -> std::optional<QPoint> {
        const int x = obj.value(keyX).toInt(-1), y = obj.value(keyY).toInt(-1);
        if (pixels) {
            if (x<0 || y<0 || x>=client.width() || y>=client.height()) return {};
            return QPoint(x,y);
        }
        if (x < 0 || x > 1000 || y < 0 || y > 1000) return {};
        return QPoint(qRound(x * ((client.width()-1)/1000.0)), qRound(y * ((client.height()-1)/1000.0)));
    };
    const auto p = position("x", "y");
    if (!p) return {};
    if (obj.size()==3) {
        if (name=="click") return Action{Kind::Click,*p};
        if (name=="move") return Action{Kind::Move,*p};
        if (name=="double_click") return Action{Kind::DoubleClick,*p};
        if (name=="right_click") return Action{Kind::RightClick,*p};
    }
    if (name == "scroll" && obj.size() == 4) {
        const auto dy = obj.value("dy").toInt(0);
        if (dy && dy >= -10 && dy <= 10) return Action{Kind::Scroll, *p, note, {}, dy};
    }
    if (name == "drag" && obj.size() == 5) {
        const auto end = position("toX", "toY");
        if (end && *end != *p) return Action{Kind::Drag, *p, {}, *end};
    }
    return {};
}
}
