#pragma once
#include <QRect>
#include <QString>
#include <QList>
#include <functional>
#include <optional>
namespace hug {
inline bool hugLinkEntry(const QString &label) {
    const auto name=label.simplified().toCaseFolded();
    return name=="huglink" || name=="huglink.exe" || name.startsWith("huglink - ") ||
           name.startsWith("huglink,") || name.startsWith(QStringLiteral("huglink，"));
}
struct Node {
    int parent = 0; // zero is the root's parent; exposed indices start at one
    QString runtime, role, name, automationId, className;
    QRect bounds;
    bool enabled = false, visible = false;
    std::optional<bool> checked;
    int reference=0; // ephemeral, assigned only to a visible option in one observation
    bool option() const { return role=="radio" || role=="checkbox"; }
    bool clickable() const { return visible && enabled && !runtime.isEmpty() && !bounds.isEmpty(); }
};
struct Tree {
    QList<Node> nodes;
    bool truncated = false;
    QString documentId() const {
        QString id;
        for (const auto &n:nodes) {
            if (n.role!="document" || !n.visible || n.bounds.isEmpty()) continue;
            if (n.runtime.isEmpty() || !id.isEmpty()) return {};
            id=n.runtime;
        }
        return truncated ? QString{} : id;
    }
    QList<int> search(const QString &query) const;
    static QString relationships(const QList<Node> &listed,const QString &focus);
    QString screenHints(QPoint origin,QSize screen,const std::function<bool(QPoint)> &visible,
                        QList<Node> *listed=nullptr,int frame=0,
                        const QRect &region={},QSize localImage={}) const;
    QString summary(const QString &query = {},int serial=0,QList<int> *shown=nullptr) const;
    const Node *at(int id) const { return id > 0 && id <= nodes.size() ? &nodes.at(id-1) : nullptr; }
};
}
