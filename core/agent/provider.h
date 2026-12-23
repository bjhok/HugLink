#pragma once
#include <QUrl>
#include <QJsonObject>
#include <QJsonArray>

namespace hug {
enum class Api { Ollama, OpenAI, DeepSeek, Qwen };
struct Provider {
    Api api;
    QUrl endpoint;
    QString model;
    static Provider deepSeek();
    static Provider qwen();
    static bool hasDeepSeekVision(const QByteArray &response);
    bool valid() const;
    QByteArray request(const QString &task, const QString &previous, const QByteArray &jpeg, const QString &focusedRole = {},
                       const QString &context = {}, bool exportFiles = false, bool primary = false) const;
    QByteArray pointCheck(const QString &goal,const QString &action,const QByteArray &jpeg,const QJsonArray &prior={}) const;
    QByteArray planRequest(const QString &task, const QString &history, bool desktop, bool primary) const;
    QByteArray content(const QByteArray &response) const;
private:
    QByteArray imageRequest(const QString &rules,const QString &prompt,const QByteArray &jpeg,int tokens) const;
};
}
