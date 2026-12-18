#pragma once
#include <QRect>
#include <QString>
#include <QList>
#include <functional>
namespace hug {
struct Node {
    int parent = 0; // zero is the root's parent; exposed indices start at one
    QString runtime, role, name, automationId, className;
    QRect bounds;
    bool enabled = false, visible = false;
    bool clickable() const { return visible && enabled && !runtime.isEmpty() && !bounds.isEmpty(); }
};
struct Tree {
    QList<Node> nodes;
    bool truncated = false;
    QList<int> search(const QString &query) const;
    QString screenHints(QPoint origin,QSize screen,const std::function<bool(QPoint)> &visible) const;
    QString summary(const QString &query = {}) const;
    const Node *at(int id) const { return id > 0 && id <= nodes.size() ? &nodes.at(id-1) : nullptr; }
};
}
