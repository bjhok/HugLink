// Primary-monitor execution loop adapted from Opensky app/main.js execute() and input-guard.js.
// See third_party/opensky/LICENSE. No task-wide HWND binding: each keyboard step has its own lease.
#include "session.h"
#include "core/policy/delegation.h"
#include <QBuffer>
#include <QGuiApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

using namespace hug;
namespace {
struct Shot { QImage frame; QByteArray request, hash; Control focus; QSize size, imageSize; };
QString visibleControls(screen::Identity focus,QSize size) {
    if (!focus) return {};
    auto target=Target::bind(focus.window);
    if (!target) return {};
    const auto controls=readTree(*target);
    const auto hints=controls.screenHints(target->area.topLeft(),size,[&](QPoint point){
        const auto hit=screen::hit(point);
        return hit.window==focus.window && hit.pid==focus.pid;
    });
    const bool current=target->current();
    target->release();
    return current ? hints : QString{};
}
bool samePatch(const Patch &p) {
    return !p.pixels.isNull() && screen::capture(p.bounds)==p.pixels;
}
}
// Adapted from Opensky visibility.js. Never bring the command bar back to the foreground.
void Session::parkBar() {
    if (!bar || parked || !IsWindowVisible(bar) || GetForegroundWindow()==bar) return;
    parked=ShowWindow(bar,SW_HIDE)!=0;
}
void Session::restoreBar() {
    if (!parked) return;
    parked=false;
    if (IsWindow(bar) && !IsWindowVisible(bar)) ShowWindow(bar,SW_SHOWNOACTIVATE);
}
void Session::startDisplay() {
    officeMode=false;
    autoInput=prefs.profile().automatic;
    exportFiles=true;
    task.start();
    display.active=true;
    // Chat Completions uses native tools for visual turns. Ollama's older visual
    // models stay on the JSON adapter unless the user selected native tools.
    if (provider.api!=Api::Ollama || prefs.profile().firstFrame) {
        display.agent.emplace(goal,conversation);
        history.clear();
    }
    display.size=screen::size();
    if (previous && !foreground.unchanged(*previous))
        return finish(QStringLiteral("请求期间目标已变化，未发送主屏画面"));
    if (previous) previous->activate();
    // If the bar was the first window after startup there may be no tracked app yet.
    // Let Windows pick the foreground by hiding the bar, never by injecting an Alt key.
    if (bar && GetForegroundWindow()==bar && IsWindowVisible(bar))
        parked=ShowWindow(bar,SW_HIDE)!=0;
    show(QStringLiteral("主屏操作 · AI控制鼠标和键盘 · 停止 停止"));
    readyDisplay(40);
}

void Session::readyDisplay(int retries) {
    if (!retries) return finish(QStringLiteral("未能恢复原键盘焦点，或按键尚未松开"));
    if (retries==40 || screen::held() || (bar && GetForegroundWindow()==bar)) {
        QTimer::singleShot(35,this,[this,retries,id=task.ticket()]{
            if (task.ticket()==id && valid()) readyDisplay(retries-1);
        });
        return;
    }
    if (previous && !foreground.unchanged(*previous))
        return finish(QStringLiteral("窗口焦点没有回到原应用，未发图"));
    display.watching=true;
    guard.setInterval(35);
    task.selected();
    observeDisplay();
}

void Session::observeDisplay() {
    if (!valid()) return;
    const auto phase=task.phase();
    const bool started=(phase==Task::Thinking || phase==Task::Verifying)
        ? task.reobserve(task.ticket()) : task.observe();
    if (!started) return finish(QStringLiteral("无法继续观察"));
    show(QStringLiteral("正在观察主屏 · 移动鼠标或 停止 停止"));
    if (bar && GetForegroundWindow()==bar)
        return finish(QStringLiteral("对话条仍在前台，未发送主屏截图，请先点击目标应用"));
    parkBar();
    display.origin=screen::focus();
    QTimer::singleShot(40,this,[this,id=task.ticket()]{
        if (task.thinking(id) && valid()) captureDisplay();
    });
}
void Session::captureDisplay() {
    capturing=true;
    auto watcher=new QFutureWatcher<Shot>(this);
    connect(watcher,&QFutureWatcher<Shot>::finished,this,[this,watcher,id=task.ticket()]{
        capturing=false;
        watcher->deleteLater();
        if (!task.thinking(id) || !valid()) return;
        restoreBar();
        const auto shot=watcher->result();
        if (shot.size.isEmpty()) return retryDisplay(QStringLiteral("无法读取当前显示器画面，请重试"));
        if (screen::size()!=shot.size) {
            display.size=screen::size();
            history+=QStringLiteral("显示器尺寸已变化，正在重新观察。\n");
            return observeDisplay();
        }
        display.size=shot.size;
        display.imageSize=shot.imageSize;
        if (screen::focus()!=display.origin) {
            history+=QStringLiteral("前台窗口已变化，正在按当前画面重新观察。\n");
            return observeDisplay();
        }
        if (shot.frame.isNull()) return retryDisplay(QStringLiteral("系统未能采集当前显示器画面，请重试"));
        if (shot.request.isEmpty()) return finish(QStringLiteral("主屏截图失败，未发送"));
        display.snapshot=shot.focus;
        display.frameHash=shot.hash;
        frame=shot.frame;
        send(shot.request,id);
    });
    if (display.agent) {
        display.agent->complete(history);
        history.clear();
    }
    watcher->setFuture(QtConcurrent::run([focus=display.origin,p=provider,intent=goal,
            prior=history,last=proposed,before=baseline,agent=display.agent,shareHints=prefs.profile().firstFrame,previousHash=display.frameHash]() -> Shot {
        const auto size=screen::size();
        if (size.isEmpty()) return {};
        const auto control=focus ? screen::inspectFocus(focus) : Control{};
        const auto hints=agent && shareHints ? visibleControls(focus,size) : QString{};
        if (screen::focus()!=focus) return {{},{},{},control,size,{}};
        const auto cursor=screen::cursor();
        if (!cursor) return {{},{},{},control,size,{}};
        const auto source=screen::capture(QRect(QPoint{},size));
        if (source.isNull()) return {{},{},{},control,size,{}};
        auto scaled=source;
        if (size.width()>1600 || size.height()>1600) scaled=source.scaled(1600,1600,Qt::KeepAspectRatio,Qt::SmoothTransformation);
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        if (!buffer.open(QIODevice::WriteOnly) || !scaled.save(&buffer,"JPEG",85)) return {source,{},{},control,size,scaled.size()};
         auto context=QStringLiteral("Primary display: %1x%2 physical pixels. Image sent to model: %3x%4 pixels. Pointer: (%5,%6) physical pixels. Use normalized coordinates for desktop actions; pixel coordinates refer to the physical display and are mapped from the image when needed.")
            .arg(size.width()).arg(size.height()).arg(scaled.width()).arg(scaled.height()).arg(cursor->x()).arg(cursor->y());
        if (last.kind==Kind::Type && verify(last,before,control)==Evidence::Inserted)
            context+=QStringLiteral(" 已读回新增文字。 ");
        const auto hash=QCryptographicHash::hash(jpeg,QCryptographicHash::Sha256);
        if (agent) {
            if (!control.role.isEmpty()) context+=" Focus role: "+control.role;
            if (!previousHash.isEmpty()) context+=hash==previousHash?" Screen unchanged.":" Screen changed; verify outcome.";
             return {source,agent->request(p,jpeg,context+hints),hash,control,size,scaled.size()};
        }
        return {source,p.request(intent,prior,jpeg,control.role,context,true,true),hash,control,size,scaled.size()};
    }));
}

void Session::toolReply(const QByteArray &response) {
    const auto turn=display.agent->receive(provider.api,response,display.size);
    display.waitAfter=turn.waitAfter;
    if (turn.type!=DesktopTurn::Wait) display.waits=0;
    switch (turn.type) {
    case DesktopTurn::Error:
    case DesktopTurn::Answer: return finish(turn.text);
    case DesktopTurn::Retry: return retryDisplay(turn.text);
    case DesktopTurn::Wait: return waitDisplay();
    case DesktopTurn::Input: return submitBatch(turn.actions);
    case DesktopTurn::Mark:
        if (!task.redirect(task.ticket())) return;
        task.selected();
        display.overlay=std::make_unique<ScreenOverlay>(turn.marks);
        display.overlay->show();
        show(QStringLiteral("主屏标注 · 7 秒后清除 · 停止 停止"));
        QTimer::singleShot(7000,this,[this,id=task.ticket()]{
            if (id!=task.ticket() || !valid()) return;
            display.overlay.reset();
            history=QStringLiteral("已显示标注 7 秒并清除。没有点击或输入。无需重复标注。");
            observeDisplay();
        });
        return;
    case DesktopTurn::Copy:
        if (turn.crop.isEmpty() || !frame.rect().contains(turn.crop)) return finish(QStringLiteral("截图区域无效"));
        proposed={Kind::CopyRegion,turn.crop.topLeft(),{},turn.crop.bottomRight()};
        if (!task.propose(task.ticket(),proposed)) return finish(QStringLiteral("截图请求已过期"));
        images->image=frame.copy(turn.crop).scaled(336,160,Qt::KeepAspectRatio,Qt::SmoothTransformation);
        show(proposed.preview()+QStringLiteral("\n批准 允许一次 · 停止 停止"));
        return;
    case DesktopTurn::Export:
        releaseSource();
        restoreBar();
        display={};
        openCreated=false;
        unopened=0;
        task.plan();
        return runPlan(turn.files,task.ticket());
    case DesktopTurn::Open:
        if (!turn.app || !valid()) return;
        if (display.lastBatch=="open:"+turn.text && display.lastFrameHash==display.frameHash)
            return retryDisplay(QStringLiteral("应用未出现在屏幕上，已阻止重复启动。"));
        display.lastBatch="open:"+turn.text;
        display.lastFrameHash=display.frameHash;
        if (!launch(*turn.app)) return retryDisplay(QStringLiteral("启动请求失败，请勿重复启动。"));
        history=QStringLiteral("已请求启动 %1，必须检查新画面确认窗口和焦点。\n").arg(turn.text);
        // Do not type into a newly opened app until the model has seen its actual foreground.
        return waitDisplay();
    }
}

void Session::waitDisplay() {
    if (++display.waits>3) return finish(QStringLiteral("连续等待后页面仍未就绪，已停止"));
    if (!task.redirect(task.ticket())) return;
    task.selected();
    history+=QStringLiteral("已等待页面加载，重新观察。\n");
    show(QStringLiteral("等待页面加载 · 停止 停止"));
    QTimer::singleShot(900,this,[this,id=task.ticket()]{ if (task.ticket()==id && valid()) observeDisplay(); });
}

void Session::displayReply(const QByteArray &content) {
    if (screen::size()!=display.size || screen::focus()!=display.origin) {
        history+=QStringLiteral("显示器尺寸或前台窗口已变化，正在重新观察。\n");
        return observeDisplay();
    }
    if (auto done=parseAction(content,display.size); done && done->kind==Kind::Done) return finish(done->preview());
    const auto obj=QJsonDocument::fromJson(content).object();
    if (obj.size()==1 && obj.value("action").toString()=="wait") return waitDisplay();
    display.waits=0;
    submitBatch(parseScreenActions(content,display.size,display.imageSize));
}

void Session::submitBatch(Actions actions) {
    display.actions=std::move(actions);
    if (display.actions.isEmpty()) return retryDisplay(QStringLiteral("整批动作无效，未执行。请核对动作格式和坐标范围。"));
    QStringList signature;
    for (const auto &a:display.actions) signature<<screenPreview(a);
    const auto batch=signature.join('\n');
    if (display.lastBatch==batch && display.lastFrameHash==display.frameHash)
        return retryDisplay(QStringLiteral("画面没有变化，已阻止重复提交。请检查结果或换一种方式。"));
    display.lastBatch=batch;
    display.lastFrameHash=display.frameHash;
    display.index=0;
    advanceDisplay();
}

void Session::retryDisplay(const QString &reason) {
    if (!valid()) return;
    if (!task.repair(task.ticket())) return finish(reason);
    history+=QStringLiteral("失败：")+reason+'\n';
    frame={}; display.actions.clear(); display.clicked={}; images->image={};
    restoreBar();
    show(QStringLiteral("重新观察 %1/2 · 停止 停止").arg(task.repairCount()));
    QTimer::singleShot(350,this,[this,id=task.ticket()]{
        if (task.ticket()==id && valid()) observeDisplay();
    });
}

void Session::advanceDisplay() {
    if (!valid()) return;
    if (display.index>=display.actions.size()) return observeDisplay();
    if (task.phase()!=Task::Thinking && !task.nextStep()) return finish(QStringLiteral("动作已过期"));
    proposed=display.actions.at(display.index);
    preview=screenPreview(proposed);
    baseline={}; patch={}; endPatch={}; images->image={};
    display.offset=0;
    const auto focus=screen::focus();
    if (proposed.pointer()) {
        RECT bounds{};
        if (bar && GetWindowRect(bar,&bounds) && (PtInRect(&bounds,{proposed.point.x(),proposed.point.y()}) ||
            (proposed.kind==Kind::Drag && PtInRect(&bounds,{proposed.end.x(),proposed.end.y()})))) parkBar();
        display.destination=screen::hit(proposed.point);
        if (!display.destination && proposed.kind!=Kind::Move)
            return finish(QStringLiteral("目标点被对话条遮挡或不可用，请先移开对话条"));
        if (proposed.kind==Kind::Drag) {
            display.end=screen::hit(proposed.end);
            if (!display.end) return finish(QStringLiteral("拖拽终点不可用"));
        }
        if (proposed.kind!=Kind::Move) {
            patch=Patch::around(frame,proposed.point);
            if (proposed.kind==Kind::Drag) endPatch=Patch::around(frame,proposed.end);
        }
        display.origin=focus;
        if (proposed.kind!=Kind::Click) return reviewDisplay();
    } else {
        if (!focus || (display.clicked && (display.clicked.window!=focus.window || display.clicked.pid!=focus.pid)))
        {
            display.actions.clear();
            history+=QStringLiteral("前台窗口已变化，正在重新观察。\n");
            return observeDisplay();
        }
        display.origin=focus;
    }
    capturing=true;
    auto watcher=new QFutureWatcher<Control>(this);
    connect(watcher,&QFutureWatcher<Control>::finished,this,[this,watcher,id=task.ticket()]{
        watcher->deleteLater(); capturing=false;
        if (!task.thinking(id) || !valid()) return;
        baseline=watcher->result();
        if (display.origin!=screen::focus() || screen::size()!=display.size) {
            history+=QStringLiteral("显示器或前台窗口已变化，正在重新观察。\n");
            return observeDisplay();
        }
        if (baseline.blocked) return finish(QStringLiteral("目标控件受保护，未输入"));
        if (!proposed.pointer() && !display.index && !display.snapshot.id.isEmpty() && !display.snapshot.stable(baseline)) {
            history+=QStringLiteral("输入框内容已变化，正在重新观察。\n");
            return observeDisplay();
        }
        reviewDisplay();
    });
    watcher->setFuture(QtConcurrent::run([focus,click=proposed.kind==Kind::Click,dest=display.destination,p=proposed.point]{
        return click ? screen::inspectPoint(dest,p) : screen::inspectFocus(focus);
    }));
}

void Session::reviewDisplay() {
    if (!task.propose(task.ticket(),proposed)) return finish(QStringLiteral("动作已过期"));
    const bool automatic=autoInput && automaticInput(proposed,baseline);
    if (autoInput) return commitDisplay();
    restoreBar();
    if (!patch.pixels.isNull()) images->image=patch.marked();
    show(QStringLiteral("主屏 %1/%2 · %3\n请在对话条点击批准或停止").arg(display.index+1).arg(display.actions.size()).arg(preview));
}

void Session::commitDisplay() {
    if (!valid() || !task.consume(task.ticket())) return;
    images->image={};
    const auto id=task.ticket();
    if (screen::size()!=display.size || display.origin!=screen::focus()) {
        history+=QStringLiteral("显示器或前台窗口已变化，正在重新观察。\n");
        return observeDisplay();
    }
    if (proposed.kind==Kind::CopyRegion) {
        // Always copy the exact pixels that were previewed, never a later desktop frame.
        auto clipboard=QGuiApplication::clipboard();
        const auto crop=frame.copy(QRect(proposed.point,proposed.end));
        if (!clipboard || crop.isNull()) return finish(QStringLiteral("无法读取预览区域"));
        clipboard->setImage(crop);
        if (task.phase()!=Task::Verifying) return;
        if (id!=task.ticket() || !valid()) return;
        history=QStringLiteral("已向系统剪贴板提交确认的截图区域，未粘贴。");
        task.review(id,Evidence::Unknown,false);
        return observeDisplay();
    }
    if (proposed.pointer()) {
        if (proposed.kind!=Kind::Move) parkBar();
        QTimer::singleShot(parked ? 40 : 0,this,[this,id]{
            if (task.ticket()!=id || !valid()) return;
            if (screen::size()!=display.size || display.origin!=screen::focus()) {
                history+=QStringLiteral("显示器或前台窗口已变化，正在重新观察。\n");
                return observeDisplay();
            }
            if (!patch.pixels.isNull() && (!samePatch(patch) || (!endPatch.pixels.isNull() && !samePatch(endPatch))))
                return retryDisplay(QStringLiteral("主屏目标区域已变化，未点击，请重新定位"));
            if (!screen::move(proposed.point)) return finish(QStringLiteral("光标未能精确到达目标点"));
            display.cursor=proposed.point;
            QTimer::singleShot(18,this,[this,id]{ if (task.ticket()==id && valid()) injectDisplay(); });
        });
        return;
    }
    // UIA is an optional identity/password check, never required to locate a click.
    capturing=true;
    auto watcher=new QFutureWatcher<Control>(this);
    connect(watcher,&QFutureWatcher<Control>::finished,this,[this,watcher,id]{
        watcher->deleteLater(); capturing=false;
        if (task.ticket()!=id || !valid()) return;
        const auto now=watcher->result();
        if (display.origin!=screen::focus() || screen::size()!=display.size) {
            history+=QStringLiteral("显示器或前台窗口已变化，正在重新观察。\n");
            return observeDisplay();
        }
        if (now.blocked || now.id!=baseline.id || (!baseline.id.isEmpty() && !baseline.stable(now)))
            return finish(QStringLiteral("输入目标已变化或受保护"));
        injectDisplay();
    });
    watcher->setFuture(QtConcurrent::run([focus=display.origin]{return screen::inspectFocus(focus);}));
}

void Session::injectDisplay() {
    Action step=proposed;
    if (screen::size()!=display.size || display.origin!=screen::focus()) {
        display.actions.clear();
        history+=QStringLiteral("显示器或前台窗口已变化，正在重新观察。\n");
        return observeDisplay();
    }
    if (step.pointer()) {
        if (step.kind!=Kind::Move && screen::hit(step.point)!=display.destination)
            return retryDisplay(QStringLiteral("目标窗口已变化，正在重新定位"));
        if (!screen::move(step.point) || screen::cursor()!=step.point ||
            (step.kind==Kind::Drag && screen::hit(step.end)!=display.end))
            return retryDisplay(QStringLiteral("光标或目标窗口已变化，正在重新定位"));
        if (step.kind==Kind::Move) return displaySubmitted();
    } else if (screen::focus()!=display.origin) {
        display.actions.clear();
        history+=QStringLiteral("键盘焦点已变化，正在重新观察。\n");
        return observeDisplay();
    }
    if (step.kind==Kind::Type) {
        const int count=step.text.at(display.offset).isHighSurrogate()?2:1;
        step.text=step.text.mid(display.offset,count);
        display.offset+=count;
    }
    const auto error=screen::inject(step,step.pointer()?display.destination:display.origin);
    if (!error.isEmpty()) {
        if (error.contains(QStringLiteral("焦点变化")) || error.contains(QStringLiteral("命中窗口已变化"))) {
            display.actions.clear();
            history+=QStringLiteral("执行前窗口或焦点已变化，正在重新观察。\n");
            return observeDisplay();
        }
        return finish(error);
    }
    if (step.kind==Kind::Drag) display.cursor=step.end;
    if (step.kind==Kind::Type && display.offset<proposed.text.size()) {
        QTimer::singleShot(15,this,[this,id=task.ticket()]{ if (task.ticket()==id && valid()) injectDisplay(); });
        return;
    }
    displaySubmitted();
}

void Session::displaySubmitted() {
    restoreBar();
    ++display.submitted;
    ++display.index;
    const auto id=task.ticket();
    task.review(id,Evidence::Unknown,false);
    history+=QStringLiteral("已提交，需核对画面：")+preview+'\n';
    display.clicked={};
    if (proposed.kind==Kind::Click || proposed.kind==Kind::DoubleClick || proposed.kind==Kind::RightClick)
        display.clicked=display.destination;
    else display.clicked=display.origin;
    // Model coordinates after any mutating step may now be stale. Re-observe before another click.
    if (proposed.kind!=Kind::Move && display.index<display.actions.size() &&
        (display.actions.at(display.index).pointer() || proposed.kind==Kind::Drag || proposed.kind==Kind::Scroll ||
         proposed.kind==Kind::DoubleClick || proposed.kind==Kind::RightClick ||
         (proposed.kind==Kind::Press && proposed.text!="ctrl+a"))) {
        display.actions.clear();
        history+=QStringLiteral("界面可能已变化，剩余动作未执行，需按新画面规划。\n");
    }
    if (display.index>=display.actions.size()) { frame={}; display.clicked={}; }
    show(QStringLiteral("主屏已提交 %1 步 · 停止 停止").arg(display.submitted));
    const int delay=display.index<display.actions.size() ? 120 : (display.waitAfter ? 900 : 400);
    if (delay==900) history+=QStringLiteral("批次结束后已等待加载。\n");
    QTimer::singleShot(delay,this,[this,id]{
        if (task.ticket()==id && valid()) advanceDisplay();
    });
}
