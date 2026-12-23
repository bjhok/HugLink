#pragma once
#include "office.h"
#include "provider.h"
#include "core/policy/screen_actions.h"
#include <QSet>
#include <QRect>

namespace hug {
struct ScreenMark {
    QString kind;
    QRect bounds; // normalized 0..1000, independent of UI scaling
    QString label;
};
// Only native tool calls can produce executable steps. Plain assistant text is inert.
struct DesktopTurn {
    enum Type { Error, Retry, Answer, Input, Open, Wait, Export, Mark, Copy, Inspect } type=Error;
    QString text;
    Actions actions;
    std::optional<OfficeTool> app;
    OfficePlan files;
    bool waitAfter=false;
    QList<ScreenMark> marks;
    QRect crop;
    QPoint inspection;
    bool rejectedClick=false;
    QJsonObject progress;
    QString unapprovedApp;
};

class DesktopAgent {
public:
    DesktopAgent(const QString &goal, const QJsonArray &conversation);
    QByteArray request(const Provider &, const QByteArray &jpeg, const QString &observation) const;
    DesktopTurn receive(Api api, const QByteArray &response, QSize size,const QList<Node> &listed={},const Screenshot &shot={});
    bool complete(const QString &result);
private:
    QString goal;
    QJsonArray messages;
    qsizetype transcriptStart=0;
    QSet<QString> seen;
    QString pending;
};

// Streaming Chat Completions. An unfinished call is never a response.
class CompletionStream {
public:
    bool feed(const QByteArray &bytes);
    QByteArray result() const;
    QString partial() const { return content; }
private:
    bool event();
    QByteArray line, data;
    QString content, generation, callId, name, arguments, reason;
    bool cr=false, tool=false, ended=false, failed=false;
    qsizetype received=0;
};
}
