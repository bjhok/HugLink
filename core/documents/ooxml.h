#pragma once
#include <QByteArray>
#include <QJsonArray>
#include <QString>

namespace hug::ooxml {
// All package parts and relationships are local constants; only text and numbers come from the task.
QByteArray word(const QString &title, const QString &body);
QByteArray excel(const QJsonArray &rows);
}
