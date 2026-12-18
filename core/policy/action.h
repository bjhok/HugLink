#pragma once
#include <QPoint>
#include <QSize>
#include <QStringList>
#include <optional>

namespace hug {
enum class Kind { Click, Type, Done, Scroll, Drag, Press, Node, Find, Switch, Move, DoubleClick, RightClick, CopyRegion };
struct Action {
    Kind kind;
    QPoint point;
    QString text;
    QPoint end;
    int amount = 0;
    bool pointer() const {
        return kind == Kind::Click || kind == Kind::Drag || kind == Kind::Scroll ||
               kind == Kind::Move || kind == Kind::DoubleClick || kind == Kind::RightClick;
    }
    QString preview() const;
};
// Canonical order of modifiers, followed by exactly one non-modifier key.
bool validInputText(const QString &text);
QString normalizeChord(const QString &text);
std::optional<Action> parseAction(const QByteArray &json, QSize client, bool pixels=false);
}
