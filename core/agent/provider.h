#pragma once
#include <QUrl>
#include <QJsonObject>

namespace hug {
enum class Api { Ollama, OpenAI, DeepSeek };
struct Provider {
    Api api;
    QUrl endpoint;
    QString model;
    static Provider deepSeek();
    static bool hasDeepSeekVision(const QByteArray &response);
    bool valid() const;
    QByteArray request(const QString &task, const QString &previous, const QByteArray &jpeg, const QString &focusedRole = {},
                       const QString &context = {}, bool exportFiles = false, bool primary = false) const;
    QByteArray planRequest(const QString &task, const QString &history, bool desktop, bool primary) const;
    QByteArray content(const QByteArray &response) const;
};
}
