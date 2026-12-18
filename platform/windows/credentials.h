#pragma once
#include <QUrl>

namespace hug {
QByteArray credential(const QUrl &endpoint);
QString configureCredential(const QUrl &endpoint);
}
