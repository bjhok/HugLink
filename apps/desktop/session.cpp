#include "session.h"
#include "core/logging.h"
#include "platform/windows/selection.h"
#include "platform/windows/apps.h"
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
QString qwenError(int status) {
    switch (status) {
    case 0: return QStringLiteral("无法连接千问，请检查网络或 TLS 设置");
    case 401: return QStringLiteral("千问 API 密钥无效，请重新配置（401）");
    case 402: return QStringLiteral("千问账户额度不足（402）");
    case 429: return QStringLiteral("千问请求频率超限，请稍后重试（429）");
    default: return QStringLiteral("千问请求失败（HTTP %1）").arg(status);
    }
}
}

QString Session::previewUrl() const {
    return images->image.isNull() ? QString() : "image://click/" + QString::number(task.ticket());
}
Session::Session(Preview *images, QString output, Launcher launch)
    : outputRoot(std::move(output)), launcher(std::move(launch)), images(images) {
    connect(&prefs, &Preferences::connectionChanged, this, &Session::clearChat);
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
void Session::show(const QString &text, bool approval) {
    needsApproval = approval;
    message = text;
    shown.restart();
    emit changed();
}
void Session::finish(const QString &text) {
    log("hug.session")->info(QStringLiteral("任务结束: %1").arg(text.simplified().left(400)));
    rememberTurn(text);
    stopFrames();
    restoreBar();
    display={};
    progress={};
    shotView={};
    inspectCenter.reset();
    shownNodes.clear();
    lookRequests=0;
    failureReason.clear();
    failureStreak=0;
    windowEffect.reset();
    clickedDocument.clear();
    requiredDocument.clear();
    windowEvidence=Evidence::Unknown;
    previous.reset();
    browserCandidate.reset();
    pendingApp.reset();
    task.stop();
    releaseSource();
    for (auto &choice : scope) choice.unpin();
    scope.clear();
    activeWindow = 0;
    tree = {};
    windowNode.reset();
    lastWindowClick=-1;
    lastWindowPatch={};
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
    abortRequest();
    plan.clear();
    nextPlanStep=-1;
    goal.clear();
    history.clear();
    preview.clear();
    show(text);
}
void Session::abortRequest() {
    if (reply) {
        log("hug.session")->debug(QStringLiteral("中止尚未完成的模型请求"));
        auto old = reply;
        reply = nullptr;
        old->disconnect(this);
        old->abort();
        old->deleteLater();
    }
}
void Session::cancel() {
    if (active()) {
        log("hug.session")->warn(QStringLiteral("收到停止请求"));
        finish(QStringLiteral("已停止 · 已提交的输入或文件不会自动撤销"));
    }
}
void Session::pauseForTimeout() {
    if (!active() || paused()) return;
    deadline=0;
    pauseDisplay(QStringLiteral("已达 %1 分钟上限，任务已保留。点「继续」再运行最多 %1 分钟。")
                 .arg(prefs.profile().taskMinutes));
}
bool Session::valid() {
    if (!active()) return false;
    if (paused()) return false;
    if (canPause() && externalInput()) {
        if (display.resuming) {
            display.quietUntil=budget.elapsed()+display.quietMs;
            return true;
        }
        pauseDisplay(QStringLiteral("检测到你在操作电脑，已暂停。准备好后点「继续」重新观察。"));
        return false;
    }
    // A switch away and back invalidates a pending decision even when the
    // same HWND has focus again by the time the network reply arrives.
    if (display.watching && reply && (screen::size()!=display.size || screen::focus()!=display.origin))
        display.stale=true;
    // An in-flight file write or launch must finish once. runStep checks the
    // deadline at the next boundary, so resume cannot repeat that operation.
    if (budget.elapsed()>=deadline && task.phase()!=Task::Running) {
        pauseForTimeout();
        return false;
    }
    if (task.phase()==Task::Selecting && !requiredDocument.isEmpty()) return true;
    if (!display.watching && target && !target->current(task.phase() != Task::Reviewing && task.phase() != Task::Verifying)) {
        const auto current=foreground.current();
        if (current && current->handle==target->window && current->process==target->pid &&
            (!clickedDocument.isEmpty() || matchesApplication(current->process,OfficeTool::Browser))) {
            scope[activeWindow].title=current->title;
            if (scope[activeWindow].matches()) {
                if (!clickedDocument.isEmpty() && budget.elapsed()<=navigationUntil &&
                    autoInput && continuous && target->current(false) && requiredDocument.isEmpty()) {
                    // Revoke the old decision before inspecting the new UI. A title
                    // match alone never authorizes a different document or tab.
                    requiredDocument=std::exchange(clickedDocument,QString{});
                    task.start();
                    abortRequest();
                    proposed={}; baseline={}; patch={}; endPatch={}; images->image={};
                    windowNode.reset(); inspectCenter.reset(); query.clear();
                    show(QStringLiteral("正在核对原窗口和文档"));
                    QTimer::singleShot(180,this,[this,id=task.ticket()]{refreshDocument(id);});
                    return false;
                }
                releaseSource();
                pauseDisplay(QStringLiteral("窗口内容或焦点已变化，已丢弃旧动作。确认「%1」后点继续。").arg(current->title.simplified().left(80)));
                return false;
            }
        }
        finish(QStringLiteral("目标或焦点已变化，任务停止，请核对结果"));
    }
    return active();
}
void Session::refreshDocument(quint64 id) {
    if (task.ticket()!=id || !target || requiredDocument.isEmpty()) return;
    if (capturing) {
        QTimer::singleShot(100,this,[this,id]{refreshDocument(id);});
        return;
    }
    if (!target->current(false) || !scope.at(activeWindow).matches()) {
        releaseSource();
        return pauseDisplay(QStringLiteral("窗口尚未稳定，请核对后继续。"));
    }
    auto fresh=Target::bind(target->window);
    if (!fresh || fresh->pid!=target->pid || fresh->title!=scope.at(activeWindow).title) {
        if (fresh) fresh->release();
        releaseSource();
        return pauseDisplay(QStringLiteral("原窗口已变化，请核对后继续。"));
    }
    target->release();
    target=std::move(fresh);
    task.selected();
    history+=QStringLiteral("点击后窗口已更新，旧动作已丢弃，请重新核对当前内容，不要重复执行。\n");
    observe();
}
void Session::confirm() {
    if (!valid() || shown.elapsed() < 450) return;
    if (pendingApp && needsApproval) {
        if (shown.hasExpired(30000)) return finish(QStringLiteral("应用启动确认已过期，未执行"));
        const auto app=*pendingApp;
        pendingApp.reset();
        syncInput();
        show(QStringLiteral("已批准本次打开应用，正在核对目标窗口"));
        if (display.active) return openDisplay(app.tool,app.name);
        return launchAndObserve(app.tool,app.name);
    }
    if (browserCandidate && needsApproval) {
        const auto window=*browserCandidate;
        browserCandidate.reset();
        if (!window.matches() || !matchesApplication(window.process,OfficeTool::Browser))
            return finish(QStringLiteral("浏览器窗口已更换，未发送截图"));
        previous=window;
        return desktopTurn({},true);
    }
    if (task.phase() == Task::Approval && shown.hasExpired(30000))
        return finish(QStringLiteral("动作确认已超过 30 秒，请重新观察"));
    if (display.active && task.phase()!=Task::Approval) return;
    switch (task.phase()) {
    case Task::Consent:
        log("hug.session")->info(QStringLiteral("用户同意发送窗口截图"));
        return observe();
    case Task::Reviewing:
        log("hug.session")->info(QStringLiteral("用户确认继续下一轮"));
        return nextRound();
    case Task::Approval:
        log("hug.session")->info(QStringLiteral("用户批准待执行动作"));
        if (display.active) { syncInput(); return commitDisplay(); }
        if (!capturing) checkBefore();
        return;
    default: return;
    }
}

struct Observation { QImage source; QByteArray payload; Control focus; Tree controls; Progress progress; Screenshot view; QList<int> shown; };
void Session::lookAgain(std::optional<QPoint> center) {
    if (++lookRequests>3) {
        log("hug.session")->warn(QStringLiteral("连续 %1 次查看仍无动作").arg(lookRequests));
        if (autoInput) {
            lookRequests=0;
            const auto reason=QStringLiteral("多次查看仍没有操作。请检查完整画面，选择其他明确路径，或说明缺少什么信息。");
            return display.active ? retryDisplay(reason) : replan(reason);
        }
        if (display.active) return pauseDisplay(QStringLiteral("多次查看仍没有操作，请核对目标后继续。"));
        return finish(QStringLiteral("多次查看仍没有操作，请核对目标。"));
    }
    inspectCenter=center;
    log("hug.session")->info(center ? QStringLiteral("请求局部放大观察 (%1,%2)").arg(center->x()).arg(center->y())
                                    : QStringLiteral("请求重新观察完整窗口"));
    history+=center ? QStringLiteral("仅放大观察，尚未点击。\n") : QStringLiteral("重新检查完整窗口，未操作。\n");
    if (display.active) return observeDisplay();
    if (!target || !task.redirect(task.ticket())) return finish(QStringLiteral("窗口观察已失效"));
    task.selected();
    if (!continuous && scope.size()<2) return show(QStringLiteral("批准后重新截图"),true);
    QTimer::singleShot(center ? 0 : 400,this,[this,id=task.ticket()] {
        if (id==task.ticket() && valid()) observe();
    });
}
void Session::observe(std::optional<Control> expected) {
    if (!task.observe()) return finish(QStringLiteral("无法继续观察"));
    log("hug.session")->info(QStringLiteral("第 %1 轮 · 观察窗口并规划下一步").arg(task.round()));
    show(QStringLiteral("第 %1 轮 · 观察窗口并规划下一步").arg(task.round()));
    capturing = true;
    auto watcher = new QFutureWatcher<Observation>(this);
    connect(watcher, &QFutureWatcher<Observation>::finished, this, [this, watcher, id=task.ticket()] {
        capturing = false;
        watcher->deleteLater();
        if (!task.thinking(id) || !valid()) return;
        const auto result = watcher->result();
        const auto &payload = result.payload;
        if (!requiredDocument.isEmpty()) {
            const bool same=result.controls.documentId()==requiredDocument;
            requiredDocument.clear();
            if (!same) {
                const auto title=target->title.simplified().left(80);
                releaseSource();
                return pauseDisplay(QStringLiteral("无法确认仍是原文档，未发图。确认「%1」后点继续。").arg(title));
            }
            log("hug.session")->info(QStringLiteral("同一窗口及文档已核实，按新画面继续"));
        }
        tree = result.controls;
        shotView=result.view;
        shownNodes=result.shown;
        progress=result.progress;
        progress.checking=false;
        windowEffect.reset();
        windowEvidence=Evidence::Unknown;
        observed = result.focus;
        if (observed.blocked) return finish(QStringLiteral("焦点已变化、受保护或无法确认，未发送截图"));
        frame = result.source;
        if (payload.isEmpty()) return finish(gpu ? QStringLiteral("GPU 采集失败，请检查窗口或手动取消 GPU 选项重试") : QStringLiteral("窗口截图失败，未发送"));
        log("hug.session")->info(QStringLiteral("第 %1 轮窗口截图: %2x%3 · JPEG %4 字节 · 控件提示 %5 个")
            .arg(task.round()).arg(result.source.width()).arg(result.source.height())
            .arg(payload.size()).arg(result.shown.size()));
        emit changed();
        if (!task.thinking(id) || !valid()) return;
        send(payload, id);
    });
    QJsonArray names;
    for (const auto &choice : scope) names.append((choice.handle == target->window ? target->title : choice.title).left(96));
    if (scope.isEmpty()) names.append(QStringLiteral("selected window"));
    const auto context = QString::fromUtf8(QJsonDocument(QJsonObject{{"current",activeWindow+1},{"windows",names}}).toJson(QJsonDocument::Compact));
    watcher->setFuture(QtConcurrent::run([window=*target, sourceFrames=frames, p=provider, intent=goal, previous=history,
            expected=std::move(expected), context, search=query, allowExport=exportFiles, extract=selectionAllowed,
            tracking=progress,last=windowEffect,evidence=windowEvidence,serial=++shotSerial,
            center=std::exchange(inspectCenter,std::nullopt)]() mutable -> Observation {
        auto focus = inspect(window);
        if (focus.blocked || (expected && !expected->sameFocus(focus))) {
            focus.blocked = true;
            return {{}, {}, focus};
        }
        const auto selection = extract ? officeSelection(window) : QString{};
        const auto controls = center ? Tree{} : readTree(window);
        const auto source = sourceFrames->capture(window);
        if (source.isNull() || source.size()!=window.area.size()) return {};
        const auto view=Screenshot::view(serial,source.size(),1440,center);
        const auto image=view.render(source);
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        if (!buffer.open(QIODevice::WriteOnly) || !image.save(&buffer, "JPEG", 85)) return {};
        if ((expected || !focus.id.isEmpty()) && !focus.sameFocus(inspect(window))) {
            focus.blocked = true;
            return {{}, {}, focus};
        }
        tracking.observed(source,last,evidence);
        QList<int> shown;
        const auto rows=controls.summary(search,serial,&shown);
        tracking.downloads.observe(intent,rows);
        QList<Node> listed;
        for (int i=0;i<shown.size();++i) {
            listed.append(*controls.at(shown.at(i)));
            listed.last().reference=serial*100+i+1;
        }
        auto detail=context+view.description()+tracking.summary()+Tree::relationships(listed,focus.id)+"\n"+rows+"\n"+selection;
        return {source, p.request(intent, previous, jpeg, focus.role, detail, allowExport), focus, controls,tracking,view,shown};
    }));
}

void Session::send(const QByteArray &payload, quint64 id, bool checkingPoint) {
    QNetworkRequest req(provider.endpoint);
    prepareRequest(req);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    log("hug.session")->info(QStringLiteral("请求模型: %1 · 模型 %2 · 请求体 %3 字节%4")
        .arg(provider.endpoint.toString(), provider.model).arg(payload.size())
        .arg(checkingPoint ? QStringLiteral(" · 落点复核") : QString()));
    if (provider.api != Api::Ollama) {
        auto key = credential(provider.endpoint);
        if ((deepSeek() || qwen()) && key.isEmpty()) {
            const auto name = qwen() ? QStringLiteral("千问") : QStringLiteral("DeepSeek");
            log("hug.session")->warn(QStringLiteral("未找到 %1 密钥，未发送请求").arg(name));
            return finish(QStringLiteral("未找到 %1 密钥，未发送截图").arg(name));
        }
        if (!key.isEmpty()) req.setRawHeader("Authorization", "Bearer " + key);
        key.fill(0);
    }
    reply = network.post(req, payload);
    auto *request = reply;
    if (display.active && prefs.profile().liveScreen) monitorFrames();
    const auto pointerBeforeCheck=checkingPoint ? screen::cursor() : std::optional<QPoint>{};
    const auto limit = (office() || exportFiles) ? 256*1024 : maxResponse;
    request->setReadBufferSize(limit + 1);
    const auto stream=!checkingPoint && display.agent && provider.api!=Api::Ollama ? std::make_shared<CompletionStream>() : nullptr;
    auto streaming=[stream](QNetworkReply *r) {
        return stream && r->header(QNetworkRequest::ContentTypeHeader).toString().section(';',0,0).trimmed().toLower()=="text/event-stream";
    };
    connect(request, &QNetworkReply::readyRead, this, [this, request, limit, stream, streaming] {
        if (reply != request || request->isFinished()) return;
        if (!streaming(request) || request->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()!=200) {
            if (request->bytesAvailable()>limit) finish(QStringLiteral("模型响应过大，已停止"));
            return;
        }
        if (!stream->feed(request->readAll())) return finish(QStringLiteral("流式响应损坏或超限，未执行此轮动作"));
        if (!stream->partial().isEmpty() && shown.elapsed()>100)
            show(QStringLiteral("生成中\n")+stream->partial().left(2000));
    });
    QTimer::singleShot(90000, request, [this, id, request] {
        if (reply!=request || task.ticket()!=id) return;
        log("hug.session")->warn(QStringLiteral("模型请求超过 90 秒未响应"));
        if (canPause()) return pauseDisplay(QStringLiteral("模型超时，任务已暂停。网络恢复后点「继续」重新观察。"));
        finish(QStringLiteral("模型超时，已停止"));
    });
    connect(request, &QNetworkReply::finished, this, [this, request, id, stream, streaming, checkingPoint, pointerBeforeCheck] {
        if (reply != request) {
            request->deleteLater();
            return;
        }
        auto result = request;
        reply = nullptr;
        result->deleteLater();
        if (task.ticket() != id || !valid()) return;
        if (display.active) stopFrames();
        const int status = result->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto error=result->error();
        log("hug.session")->info(QStringLiteral("模型响应: HTTP %1 · 网络错误 %2 · Qt 错误码 %3")
            .arg(status).arg(error==QNetworkReply::NoError ? QStringLiteral("无") : result->errorString()).arg(int(error)));
        if (canPause() && (status==402 || status==429))
            return pauseDisplay(QStringLiteral("模型额度不足或请求受限（HTTP %1），已暂停并保留任务。恢复后点「继续」。").arg(status));
        if (canPause() && (status==0 || (status==200 && error!=QNetworkReply::NoError))) {
            const bool disconnected=error==QNetworkReply::RemoteHostClosedError ||
                error==QNetworkReply::TemporaryNetworkFailureError || error==QNetworkReply::NetworkSessionFailedError;
            // Discard all partial output. Only a new observation can request another decision.
            if (autoInput && disconnected && !checkingPoint && display.networkRetries<2) {
                const int attempt=++display.networkRetries;
                log("hug.session")->warn(QStringLiteral("模型连接中断，重新观察主屏 %1/2").arg(attempt));
                history+=QStringLiteral("模型连接中断，本次回复未执行。请检查最新画面，勿重放已提交的输入。\n");
                show(QStringLiteral("模型连接中断，正在重新观察 · %1/2").arg(attempt));
                QTimer::singleShot(750*attempt,this,[this,id]{
                    if (task.thinking(id) && valid()) observeDisplay();
                });
                return;
            }
            if (checkingPoint) display.needsRefocus=true;
            return pauseDisplay(QStringLiteral("模型连接中断，已保留任务。检查网络或服务后点「继续」重新观察。"));
        }
        if (error != QNetworkReply::NoError || status != 200)
            return finish(deepSeek() ? deepSeekError(status)
                               : qwen() ? qwenError(status)
                               : QStringLiteral("模型请求失败（HTTP %1），请检查服务、模型和凭据").arg(status));
        display.networkRetries=0;
        if (display.active && (screen::focus()!=display.origin || screen::size()!=display.size)) {
            history+=QStringLiteral("显示器或前台窗口已变化，正在重新观察。\n");
            return observeDisplay();
        }
        if (display.active && display.stale) {
            log("hug.session")->info(QStringLiteral("等待模型回复期间画面变化，丢弃旧回复（连续第 %1 次）").arg(display.staleTurns+1));
            if (++display.staleTurns>=3) {
                if (autoInput) return retryDisplay(QStringLiteral("画面持续变化，已丢弃旧回复，等待稳定后重新观察。"));
                return pauseDisplay(QStringLiteral("画面持续变化，已丢弃旧回复。请等界面稳定后继续。"));
            }
            history+=QStringLiteral("等待模型时主屏已明显变化，已丢弃旧回复，未执行动作。\n");
            return observeDisplay();
        }
        if (display.active) display.staleTurns=0;
        if (checkingPoint) {
            // An isolated verdict is never a tool response or a replacement action.
            if (!task.thinking(id)) return;
            if (!pointerBeforeCheck || screen::cursor()!=pointerBeforeCheck || screen::held())
                return finish(QStringLiteral("复核期间光标或按键被接管，未点击"));
            const auto verdict=QJsonDocument::fromJson(provider.content(result->readAll())).object();
            if (verdict.size()!=1 || !verdict.value("on_target").isBool())
                return retryDisplay(QStringLiteral("落点复核未通过，模型返回格式无效，未移动或点击。请重新观察。"));
            log("hug.session")->info(QStringLiteral("落点复核结果: %1")
                .arg(verdict.value("on_target").toBool() ? QStringLiteral("通过") : QStringLiteral("未通过")));
            if (!verdict.value("on_target").toBool()) {
                // Reacquire pixels, never magnify the stale frame or move the pointer.
                if (shotView.serial && !shotView.detail) inspectCenter=proposed.point;
                return retryDisplay(QStringLiteral("落点复核未通过，未移动或点击。请根据新图重新定位目标中心，目标不可见时用 wait 查看全屏。"));
            }
            return reviewDisplay();
        }
        if (display.agent) {
            if (!task.thinking(id)) return;
            if (!streaming(result)) return toolReply(result->readAll());
            if (!stream->feed(result->readAll())) return finish(QStringLiteral("模型响应异常，未执行此轮动作"));
            return toolReply(stream->result());
        }
        auto content = provider.content(result->readAll());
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
        auto response=QJsonDocument::fromJson(content).object();
        const auto notes=response.value("progress").toObject();
        if (Progress::validPlan(notes)) {
            progress.updatePlan(notes);
            response.remove("progress");
            content=QJsonDocument(response).toJson(QJsonDocument::Compact);
        }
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
        auto obj=QJsonDocument::fromJson(content).object();
        if (const auto point=shotView.inspection(obj)) return lookAgain(point);
        if (obj.size()==1 && obj.value("action")=="wait") return lookAgain({});
        if (!shotView.detail && (obj.value("action")=="type" || obj.value("action")=="press") &&
            obj.contains("screenshotId") && obj.value("screenshotId").toString()==shotView.id())
            obj.remove("screenshotId");
        if (obj.value("action")=="node") {
            const qint64 index=qint64(obj.value("id").toInt())-shotView.serial*100-1;
            if (index<0 || index>=shownNodes.size()) return replan(QStringLiteral("控件编号不属于当前截图，请只用最新编号"));
            obj["id"]=shownNodes.at(index);
        }
        const auto action = obj.contains("screenshotId") || shotView.detail ? shotView.pixelAction(obj)
            : parseAction(QJsonDocument(obj).toJson(QJsonDocument::Compact),target->area.size());
        if (!action) return replan(QStringLiteral("动作格式或参数不合法，未执行，请换用合规的单步动作"));
        if (action->kind == Kind::Done) return finishObservation(action->preview(),true);
        route(*action, id);
    });
}
