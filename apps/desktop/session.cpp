#include "session.h"
#include "platform/windows/selection.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QFutureWatcher>
#include <QBuffer>
#include <QKeyEvent>
#include <QJsonDocument>
#include <QJsonArray>
#include <QNetworkReply>
#include <QNetworkProxy>
#include "platform/windows/credentials.h"

using namespace hug;
namespace {
constexpr int maxResponse = 65536;
void prepareRequest(QNetworkRequest &req) {
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
}

QString deepSeekError(int status) {
    switch (status) {
    case 0: return QStringLiteral("无法连接 DeepSeek，请检查网络或 TLS 设置");
    case 401: return QStringLiteral("DeepSeek 密钥无效，请重新配置（401）");
    case 402: return QStringLiteral("DeepSeek 账户余额不足（402）");
    case 429: return QStringLiteral("DeepSeek 请求频率超限，请稍后重试（429）");
    default: return QStringLiteral("DeepSeek 请求失败（HTTP %1）").arg(status);
    }
}
}

QString Session::previewUrl() const {
    return images->image.isNull() ? QString() : "image://click/" + QString::number(task.ticket());
}
Session::Session(Preview *images, QString output, Launcher launch)
    : outputRoot(std::move(output)), launcher(std::move(launch)), images(images) {
    connect(&prefs, &Preferences::saved, this, &Session::clearChat);
    network.setProxy(QNetworkProxy::NoProxy);
    guard.setInterval(100);
    connect(&guard, &QTimer::timeout, this, &Session::valid);
}
Session::~Session() {
    cancel();
    removeInputGuard();
}
bool Session::eventFilter(QObject *object, QEvent *event) {
    if (event->type() == QEvent::KeyPress) {
        const auto key = static_cast<QKeyEvent *>(event);
        if ((key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter) &&
            !(key->modifiers() & Qt::ShiftModifier) && !object->property("inputMethodComposing").toBool()) {
            if (!key->isAutoRepeat() && !active()) emit submitted();
            return true;
        }
    }
    return QObject::eventFilter(object, event);
}
void Session::show(const QString &text) {
    message = text;
    shown.restart();
    emit changed();
}
void Session::finish(const QString &text) {
    rememberTurn(text);
    restoreBar();
    display={};
    previous.reset();
    task.stop();
    releaseSource();
    for (auto &choice : scope) choice.unpin();
    scope.clear();
    activeWindow = 0;
    tree = {};
    nodeId.clear();
    query.clear();
    endPatch = {};
    committed.clear();
    observed = {};
    baseline = {};
    proposed = {};
    images->image = {};
    frame = {};
    patch = {};
    guard.stop();
    guard.setInterval(100);
    removeInputGuard();
    if (reply) {
        auto old = reply;
        reply = nullptr;
        old->disconnect(this);
        old->abort();
        old->deleteLater();
    }
    plan.clear();
    goal.clear();
    history.clear();
    preview.clear();
    show(text);
}
void Session::cancel() {
    if (active()) finish(QStringLiteral("已停止 · 已提交的输入或文件不会自动撤销"));
}
bool Session::valid() {
    if (!active()) return false;
    if (budget.hasExpired(300000)) finish(QStringLiteral("已达 5 分钟上限"));
    else if (!display.watching && target && !target->current(task.phase() != Task::Reviewing && task.phase() != Task::Verifying))
        finish(QStringLiteral("目标或焦点已变化，任务停止，请核对结果"));
    return active();
}
void Session::confirm() {
    if (!valid() || shown.elapsed() < 450) return;
    if (task.phase() == Task::Approval && shown.hasExpired(30000))
        return finish(QStringLiteral("动作确认已超过 30 秒，请重新观察"));
    if (display.active && task.phase()!=Task::Approval) return;
    switch (task.phase()) {
    case Task::Consent:
        return observe();
    case Task::Reviewing:
        return nextRound();
    case Task::Approval:
        if (display.active) return commitDisplay();
        if (!capturing) checkBefore();
        return;
    default: return;
    }
}

struct Observation { QImage source; QByteArray payload; Control focus; Tree controls; };
void Session::observe(std::optional<Control> expected) {
    if (!task.observe()) return finish(QStringLiteral("已达 20 轮上限"));
    show(QStringLiteral("第 %1 / 20 轮 · 观察窗口并规划下一步 · 停止 停止").arg(task.round()));
    capturing = true;
    auto watcher = new QFutureWatcher<Observation>(this);
    connect(watcher, &QFutureWatcher<Observation>::finished, this, [this, watcher, id=task.ticket()] {
        capturing = false;
        watcher->deleteLater();
        if (!task.thinking(id) || !valid()) return;
        const auto result = watcher->result();
        const auto &payload = result.payload;
        tree = result.controls;
        observed = result.focus;
        if (observed.blocked) return finish(QStringLiteral("焦点已变化、受保护或无法确认，未发送截图"));
        frame = result.source;
        if (payload.isEmpty()) return finish(gpu ? QStringLiteral("GPU 采集失败，请检查窗口或手动取消 GPU 选项重试") : QStringLiteral("窗口截图失败，未发送"));
        send(payload, id);
    });
    QJsonArray names;
    for (const auto &choice : scope) names.append((choice.handle == target->window ? target->title : choice.title).left(96));
    if (scope.isEmpty()) names.append(QStringLiteral("selected window"));
    const auto context = QString::fromUtf8(QJsonDocument(QJsonObject{{"current",activeWindow+1},{"windows",names}}).toJson(QJsonDocument::Compact));
    watcher->setFuture(QtConcurrent::run([window=*target, sourceFrames=frames, p=provider, intent=goal, previous=history,
            expected=std::move(expected), context, search=query, allowExport=exportFiles, extract=selectionAllowed]() -> Observation {
        auto focus = inspect(window);
        if (focus.blocked || (expected && !expected->stable(focus))) {
            focus.blocked = true;
            return {{}, {}, focus};
        }
        const auto selection = extract ? officeSelection(window) : QString{};
        const auto controls = readTree(window);
        const auto source = sourceFrames->capture(window);
        auto image = source;
        if (image.isNull()) return {};
        if (image.width() > 1440 || image.height() > 1440)
            image = image.scaled(1440, 1440, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "JPEG", 85)) return {};
        if ((expected || !focus.id.isEmpty()) && !focus.stable(inspect(window))) {
            focus.blocked = true;
            return {{}, {}, focus};
        }
        return {source, p.request(intent, previous, jpeg, focus.role, context + "\n" + controls.summary(search) + "\n" + selection, allowExport), focus, controls};
    }));
}

void Session::send(const QByteArray &payload, quint64 id) {
    QNetworkRequest req(provider.endpoint);
    prepareRequest(req);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    if (provider.api != Api::Ollama) {
        auto key = credential(provider.endpoint);
        if (deepSeek() && key.isEmpty()) return finish(QStringLiteral("未找到 DeepSeek 密钥，未发送截图"));
        if (!key.isEmpty()) req.setRawHeader("Authorization", "Bearer " + key);
        key.fill(0);
    }
    reply = network.post(req, payload);
    auto *request = reply;
    const auto limit = (office() || exportFiles) ? 256*1024 : maxResponse;
    request->setReadBufferSize(limit + 1);
    const auto stream=display.agent && provider.api!=Api::Ollama ? std::make_shared<CompletionStream>() : nullptr;
    auto streaming=[stream](QNetworkReply *r) {
        return stream && r->header(QNetworkRequest::ContentTypeHeader).toString().section(';',0,0).trimmed().toLower()=="text/event-stream";
    };
    connect(request, &QNetworkReply::readyRead, this, [this, request, limit, stream, streaming] {
        if (reply != request || request->isFinished()) return;
        if (!streaming(request)) {
            if (request->bytesAvailable()>limit) finish(QStringLiteral("模型响应过大，已停止"));
            return;
        }
        if (!stream->feed(request->readAll())) return finish(QStringLiteral("流式响应损坏或超限，未执行此轮动作"));
        if (!stream->partial().isEmpty() && shown.elapsed()>100)
            show(QStringLiteral("生成中 · 停止 停止\n")+stream->partial().left(2000));
    });
    QTimer::singleShot(90000, request, [this, id, request] {
        if (reply == request && task.ticket() == id) finish(QStringLiteral("模型超时，已停止"));
    });
    connect(request, &QNetworkReply::finished, this, [this, request, id, stream, streaming] {
        if (reply != request) {
            request->deleteLater();
            return;
        }
        auto result = request;
        reply = nullptr;
        result->deleteLater();
        if (task.ticket() != id || !valid()) return;
        const int status = result->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (result->error() != QNetworkReply::NoError || status != 200)
            return finish(deepSeek() ? deepSeekError(status) : QStringLiteral("模型请求失败（HTTP %1），请检查服务、模型和凭据").arg(status));
        if (display.active && (screen::focus()!=display.origin || screen::size()!=display.size)) {
            history+=QStringLiteral("显示器或前台窗口已变化，正在重新观察。\n");
            return observeDisplay();
        }
        if (display.agent) {
            if (!task.thinking(id)) return;
            if (!streaming(result)) return toolReply(result->readAll());
            if (!stream->feed(result->readAll())) return finish(QStringLiteral("模型响应异常，未执行此轮动作"));
            return toolReply(stream->result());
        }
        const auto content = provider.content(result->readAll());
        if (office()) {
            if (handleConversation(content)) return;
            const auto steps = parseOfficePlan(content, goal);
            if (!steps) return replan(QStringLiteral("返回内容不符合工具协议或缺少授权。键鼠任务须先请求 observe，不可直接返回动作。"));
            if (!prefs.profile().desktop) {
                for (const auto &step:*steps) if (step.extension().isEmpty())
                    return finish(QStringLiteral("未授权电脑操作，未启动应用或网页。请在设置中开启电脑操作。"));
            }
            return runPlan(*steps, id);
        }
        if (!task.thinking(id)) return;
        if (exportFiles) {
            const auto files = parseWindowExport(content);
            if (files) {
                releaseSource();
                restoreBar();
                display={};
                openCreated = false;
                unopened = 0;
                task.plan();
                return runPlan(*files, task.ticket());
            }
        }
        if (handleConversation(content)) return;
        if (display.active) return displayReply(content);
        if (!target) return;
        const auto action = parseAction(content, target->area.size());
        if (!action) return replan(QStringLiteral("动作格式或参数不合法，未执行，请换用合规的单步动作"));
        if (action->kind == Kind::Done) return finish(action->preview());
        route(*action, id);
    });
}
