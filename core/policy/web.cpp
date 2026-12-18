#include "web.h"
namespace hug {
std::optional<QUrl> website(const QString &literal) {
    if (literal.size() > 2048 || literal.contains('\\') || literal.contains('@')) return {};
    const QUrl url(literal, QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || !url.userInfo().isEmpty() ||
        (url.scheme() != "https" && url.scheme() != "http")) return {};
    return url;
}
}
