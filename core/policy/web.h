#pragma once
#include <QUrl>
#include <optional>
namespace hug {
std::optional<QUrl> website(const QString &literal);
}
