#pragma once
#include "core/policy/action.h"
#include <QStringList>
#include <QRect>

namespace hug {
// Raw control values stay local and are never part of model input or history.
struct Control {
    QString id, role;
    bool blocked = false;
    bool focused = false;
    std::optional<QString> value;
    std::optional<int> toggle;
    std::optional<bool> selected;
    QString label;
    // A positive password check (or an unspecified block) must not be retried
    // like a moving window or a temporarily unavailable UIA element.
    bool transientBlock = false;
    QString reason; // Why a temporary block was reported; logged for diagnosis, never sent to the model.
    QRect screenBounds; // Physical UIA bounds of the exact peer under the pointer.
    QStringList ancestors; // Local UIA parent chain. Geometry alone cannot establish ancestry.
    QRect parentBounds;
    bool keyboardFocusable=false;
    // Hover can expose the editor behind a text peer. Neither a shared
    // rectangle nor a shared document establishes that these are one field.
    bool revealsEditor(const Control &after,QPoint point) const {
        if (blocked || after.blocked || id.isEmpty() || after.id.isEmpty() || id==after.id ||
            role!="text" || ancestors.isEmpty() || ancestors.first().isEmpty() ||
            (after.role!="edit" && !(after.role=="control" && after.keyboardFocusable)) ||
            !after.label.isEmpty() || after.selected || after.toggle ||
            (after.value && !after.value->isEmpty()) || !screenBounds.contains(point) ||
            !after.screenBounds.contains(screenBounds)) return false;
        const auto &parent=ancestors.first();
        if (parent==after.id) return true;
        return !after.ancestors.isEmpty() && parent==after.ancestors.first() &&
               parentBounds.contains(after.screenBounds) &&
               parentBounds.width()<=2*after.screenBounds.width() &&
               parentBounds.height()<=3*after.screenBounds.height();
    }
    bool childOf(const QString &parent,const QString &parentLabel,QRect bounds,QPoint point) const {
        if (blocked || id.isEmpty() || parent.isEmpty() || !ancestors.contains(parent) || screenBounds.isEmpty() ||
            !bounds.contains(screenBounds) || !screenBounds.contains(point)) return false;
        const auto text=label.simplified();
        return text.isEmpty() || parentLabel.isEmpty() || parentLabel.simplified().contains(text,Qt::CaseInsensitive);
    }
    std::optional<QPoint> clickCenter(QPoint proposed,QSize screen) const {
        // Never search for a nearby peer. Text selection, canvases and large
        // containers may have many different actions within the same peer.
        if (blocked || id.isEmpty() || !screenBounds.contains(proposed) ||
            !QRect(QPoint{},screen).contains(screenBounds)) return {};
        const bool emptyField=role=="edit" && value && value->isEmpty();
        const bool button=role=="button" || role=="radio" || role=="checkbox" ||
                          role=="link" || role=="tab" || role=="menu item";
        if (!emptyField && (!button || label.trimmed().isEmpty())) return {};
        if (screenBounds.width()>480 || screenBounds.height()>96) return {};
        const auto center=screenBounds.center();
        if (qAbs(center.x()-proposed.x())>64 || qAbs(center.y()-proposed.y())>36) return {};
        return center;
    }
    std::optional<bool> checked() const {
        if (role=="radio") return selected;
        if (role=="checkbox" && toggle && (*toggle==0 || *toggle==1)) return *toggle==1;
        return {};
    }
    static Control unavailable(const QString &why=QString()) {
        Control result;
        result.blocked = result.transientBlock = true;
        result.reason = why;
        return result;
    }
    bool protectedInput() const { return blocked && !transientBlock; }
    bool same(const Control &other) const {
        return !id.isEmpty() && id == other.id && role == other.role && !blocked && !other.blocked;
    }
    bool stable(const Control &other) const {
        return same(other) && label == other.label && focused == other.focused && value == other.value &&
               toggle == other.toggle && selected == other.selected;
    }
    // Whether both samples still refer to the same focus target. A document's
    // TextPattern value is the whole page text and changes with timers, lazy
    // loading or scrolling even though keyboard focus never moved. Edit fields
    // keep the value comparison so external edits still invalidate a pending
    // action, but container roles only need the same peer identity.
    bool sameFocus(const Control &other) const {
        if (!same(other)) return false;
        if (role == "edit") return value == other.value;
        return true;
    }
};

enum class Evidence { Unknown, Inserted, Focused, Toggled, Selected, ViewChanged };
inline Evidence verify(const Action &action, const Control &before, const Control &after) {
    if (!before.same(after)) return Evidence::Unknown;
    if (action.kind == Kind::Type && before.focused && after.focused && before.value && after.value) {
        const auto &old = *before.value, &now = *after.value;
        // Require exactly one contiguous insertion, including unchanged prefix and suffix.
        if (!action.text.isEmpty() && now.size() == old.size() + action.text.size()) {
            qsizetype suffix = 0;
            while (suffix < old.size() && now[now.size()-1-suffix] == old[old.size()-1-suffix]) ++suffix;
            for (qsizetype i = 0; i <= old.size(); ++i) {
                if (old.size()-i <= suffix && QStringView(now).sliced(i, action.text.size()) == action.text)
                    return Evidence::Inserted;
                if (i < old.size() && old[i] != now[i]) break;
            }
        }
    }
    if (action.kind == Kind::Click) {
        if (before.toggle && after.toggle && before.toggle != after.toggle) return Evidence::Toggled;
        if (before.selected == false && after.selected == true) return Evidence::Selected;
        if (!before.focused && after.focused && (after.role == "edit" || after.role == "document"))
            return Evidence::Focused;
    }
    return Evidence::Unknown;
}
inline QString evidenceText(Evidence result) {
    switch (result) {
    case Evidence::ViewChanged: return QStringLiteral("局部画面已变化，请根据下一帧检查实际结果");
    case Evidence::Inserted: return QStringLiteral("已读回新增文字");
    case Evidence::Focused: return QStringLiteral("编辑控件已获得焦点");
    case Evidence::Toggled: return QStringLiteral("开关状态已改变");
    case Evidence::Selected: return QStringLiteral("选项已选中");
    default: return QStringLiteral("无法自动核实，请人工检查");
    }
}
}
