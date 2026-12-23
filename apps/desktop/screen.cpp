// Primary-monitor execution loop adapted from Opensky app/main.js execute() and input-guard.js.
// See third_party/opensky/LICENSE. No task-wide HWND binding: each keyboard step has its own lease.
#include "session.h"
#include "core/logging.h"
#include <algorithm>
#include <QBuffer>
#include <QGuiApplication>
#include <QClipboard>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>

using namespace hug;
namespace {
const auto protectedNotice = QStringLiteral("检测到受保护的输入框，未操作。请手动处理并离开该输入框，再点「继续」。");
QString turnName(DesktopTurn::Type type) {
    switch (type) {
    case DesktopTurn::Error: return QStringLiteral("Error");
    case DesktopTurn::Retry: return QStringLiteral("Retry");
    case DesktopTurn::Answer: return QStringLiteral("Answer");
    case DesktopTurn::Input: return QStringLiteral("Input");
    case DesktopTurn::Open: return QStringLiteral("Open");
    case DesktopTurn::Wait: return QStringLiteral("Wait");
    case DesktopTurn::Export: return QStringLiteral("Export");
    case DesktopTurn::Mark: return QStringLiteral("Mark");
    case DesktopTurn::Copy: return QStringLiteral("Copy");
    case DesktopTurn::Inspect: return QStringLiteral("Inspect");
    }
    return QStringLiteral("Unknown");
}
struct Shot { QImage frame; QByteArray request, hash; Control focus; QSize size, imageSize; QList<Node> listed; Progress progress; Screenshot view; };
struct PointerCheck {
    Control control;
    std::optional<QPoint> center;
};
QString visibleControls(screen::Identity focus,QSize size,QList<Node> &listed,int frame,
                        QRect region={},QSize localImage={}) {
    if (!focus) return {};
    auto target=Target::bind(focus.window);
    if (!target) return {};
    const auto controls=readTree(*target);
    const auto hints=controls.screenHints(target->area.topLeft(),size,[&](QPoint point){
        const auto hit=screen::hit(point);
        return hit.window==focus.window && hit.pid==focus.pid;
    },&listed,frame,region,localImage);
    const bool current=target->current();
    if (!current) listed.clear();
    target->release();
    return current ? hints : QString{};
}
// Annotate only a copy of the already authorized observation. Never draw on
// the desktop or capture another window while consulting the verifier.
QByteArray markedObservation(const QImage &frame,QPoint point) {
    if (!frame.rect().contains(point)) return {};
    const auto full=frame.size().boundedTo({1280,900})==frame.size() ? frame :
        frame.scaled(1280,900,Qt::KeepAspectRatio,Qt::SmoothTransformation);
    const QRect region=QRect(point-QPoint(180,80),QSize(361,161)).intersected(frame.rect());
    const auto detail=frame.copy(region).scaled(region.size()*3,Qt::IgnoreAspectRatio,Qt::SmoothTransformation);
    QImage out(qMax(full.width(),detail.width())+32,full.height()+detail.height()+64,QImage::Format_RGB32);
    out.fill(QColor("#263342"));
    QPainter p(&out);
    p.setRenderHint(QPainter::Antialiasing);
    auto draw=[&](const QImage &image,int y,QRect source,int radius){
        const QPoint pos((out.width()-image.width())/2,y);
        p.drawImage(pos,image);
        const auto x1=(point.x()-source.left()+.5)*image.width()/source.width();
        const auto y1=(point.y()-source.top()+.5)*image.height()/source.height();
        const auto center=QPointF(pos)+QPointF(x1,y1);
        p.setPen(QPen(Qt::white,5)); p.drawEllipse(center,qreal(radius),qreal(radius));
        p.setPen(QPen(Qt::red,3)); p.drawEllipse(center,qreal(radius),qreal(radius));
        p.drawPoint(center);
    };
    draw(full,16,frame.rect(),11);
    draw(detail,full.height()+48,region,21);
    p.end();
    QByteArray jpeg;
    QBuffer buf(&jpeg);
    if (!buf.open(QIODevice::WriteOnly) || !out.save(&buf,"JPEG",92)) return {};
    return jpeg;
}
bool samePatch(const Patch &p) {
    return p.pixels.isNull() || p.matchesDisplay(screen::capture(p.bounds));
}
bool exactHoverPeer(const Control &before,const Control &after) {
    return !before.blocked && !after.blocked && before.id==after.id && before.role==after.role &&
           before.label==after.label && before.toggle==after.toggle && before.selected==after.selected &&
           (before.screenBounds.isEmpty() || before.screenBounds==after.screenBounds);
}
// Chromium/Electron often reports a whole document/pane before the pointer
// arrives and the actual list item or text peer afterwards. Accept a strict
// refinement at the same point, never a different peer in the same rectangle
// (that is how hover-replacement menus and popups would be clicked by mistake).
bool nestedHoverPeer(const Control &before,const Control &after,QPoint point) {
    if (before.blocked || after.blocked || before.id.isEmpty() || after.id.isEmpty() ||
        before.id==after.id || before.screenBounds.isEmpty() || after.screenBounds.isEmpty()) return false;
    if (!before.screenBounds.contains(point) || !after.screenBounds.contains(point)) return false;
    if (!after.childOf(before.id,before.label,before.screenBounds,point)) return false;
    if (before.toggle && after.toggle && before.toggle!=after.toggle) return false;
    if (before.selected && after.selected && before.selected!=after.selected) return false;
    if (before.screenBounds==after.screenBounds) {
        static const QStringList containers{"document","pane","group","control","window"};
        if (!containers.contains(before.role) &&
            !(before.role=="list item" && after.role=="text")) return false;
    }
    return true;
}
QRect barBounds(HWND bar) {
    RECT r{};
    if (!bar || !IsWindowVisible(bar) || IsIconic(bar) || !GetWindowRect(bar,&r)) return {};
    return {r.left,r.top,r.right-r.left,r.bottom-r.top};
}
bool positionBar(HWND bar,QPoint pos) {
    return SetWindowPos(bar,nullptr,pos.x(),pos.y(),0,0,
                        SWP_NOSIZE|SWP_NOZORDER|SWP_NOOWNERZORDER|SWP_NOACTIVATE);
}
}

// Capture exclusion does not make the window transparent to mouse input.
// Move it only if it actually blocks the action; keep it there between turns.
bool Session::clearPointerPath() {
    const auto bounds=barBounds(bar);
    if (bounds.isEmpty()) return true;
    const auto blocks=[this](QRect rect) {
        // Without capture exclusion, also clear the local verification patches.
        if (!display.barExcluded) rect.adjust(-100,-50,100,50);
        if (rect.contains(proposed.point)) return true;
        if (proposed.kind!=Kind::Drag) return false;
        const auto delta=proposed.end-proposed.point;
        const int count=std::clamp(delta.manhattanLength()/12,4,48);
        for (int i=1;i<=count;++i)
            if (rect.contains(proposed.point+delta*(double(i)/count))) return true;
        return false;
    };
    if (!blocks(bounds)) return true;
    RECT work{};
    QRect area(QPoint{},display.size);
    if (SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0))
        area=area.intersected(QRect(work.left,work.top,work.right-work.left,work.bottom-work.top));
    const auto last=area.bottomRight()-bounds.bottomRight()+bounds.topLeft();
    for (QPoint pos:{area.topLeft(),QPoint(last.x(),area.top()),QPoint(area.left(),last.y()),last}) {
        const QRect destination(pos,bounds.size());
        if (!area.contains(destination) || blocks(destination)) continue;
        if (!positionBar(bar,pos)) break;
        if (!display.savedBar || bounds.topLeft()!=display.movedBar) display.savedBar=bounds.topLeft();
        display.movedBar=pos;
        if (display.barExcluded) return true;
        // The fallback frame had a masked rectangle. Never click through it.
        display.actions.clear();
        history+=QStringLiteral("对话条已移开，请根据新画面重新定位。\n");
        observeDisplay();
        return false;
    }
    finish(QStringLiteral("对话条挡住了目标，请将它移到空白位置后重试"));
    return false;
}
void Session::restoreBar() {
    if (!bar || !IsWindow(bar)) return;
    const auto bounds=barBounds(bar);
    if (display.savedBar && !bounds.isEmpty() && bounds.topLeft()==display.movedBar)
        positionBar(bar,*display.savedBar);
    if (display.barExcluded) SetWindowDisplayAffinity(bar,WDA_NONE);
}
void Session::startDisplay() {
    officeMode=false;
    failureReason.clear();
    failureStreak=0;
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
    if (previous && GetForegroundWindow()!=previous->handle) previous->activate();
    // Keep the top-level HWND visible: hiding it would remove its taskbar button.
    if (!previous && bar && GetForegroundWindow()==bar) {
        if (auto shell=GetShellWindow()) SetForegroundWindow(shell);
    }
    if (bar) display.barExcluded=SetWindowDisplayAffinity(bar,WDA_EXCLUDEFROMCAPTURE)!=FALSE;
    log("hug.screen")->info(QStringLiteral("主屏模式启动 · 模型 %1 · 原生工具 %2 · 实时采样 %3 · 自动执行 %4")
        .arg(provider.model)
        .arg(display.agent ? QStringLiteral("开") : QStringLiteral("关"))
        .arg(prefs.profile().liveScreen ? QStringLiteral("开") : QStringLiteral("关"))
        .arg(autoInput ? QStringLiteral("开") : QStringLiteral("关")));
    show(QStringLiteral("主屏操作 · AI 控制鼠标和键盘"));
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
    syncInput();
    display.watching=true;
    guard.setInterval(35);
    task.selected();
    observeDisplay();
}

QString Session::screenStatus() const {
    if (!officeMode && target && active())
        return QStringLiteral("窗口截图 · 第 %1 轮").arg(task.round())+
            (shotView.detail ? QStringLiteral(" · 局部放大") : QString{});
    if (!display.watching || !display.active || officeMode) return {};
    const auto mode=prefs.profile().liveScreen ? QStringLiteral("主屏实时") :
        (shotView.detail ? QStringLiteral("主屏局部放大") : QStringLiteral("主屏截图"));
    if (paused()) return mode+QStringLiteral(" · 采集已暂停");
    return mode+QStringLiteral(" · 已发 %1 帧 · 已执行 %2 步").arg(display.observations).arg(display.submitted)
        +(progress.stalled ? QStringLiteral(" · 滚动未生效") : progress.selections ? QStringLiteral(" · 已核实选中 %1 次").arg(progress.selections) : QString{});
}

void Session::stopFrames() {
    ++*frameEpoch; // discard in-flight samples even if the same task is resumed
}

void Session::monitorFrames(int settleMs) {
    const auto epoch=++*frameEpoch;
    const auto id=task.ticket();
    const bool settling=settleMs>0;
    display.gate.beginWindow();
    // A slow UIA or GDI call must not hold the observation loop indefinitely.
    if (settling) QTimer::singleShot(settleMs,this,[this,epoch,id]{
        if (epoch==*frameEpoch && id==task.ticket() && valid()) observeDisplay();
    });
    QTimer::singleShot(200,this,[this,epoch,id,settling]{ sampleFrame(epoch,id,settling); });
}

void Session::sampleFrame(quint64 epoch,quint64 id,bool settling) {
    if (epoch!=*frameEpoch || id!=task.ticket() || !valid()) return;
    QTimer::singleShot(200,this,[this,epoch,id,settling]{ sampleFrame(epoch,id,settling); });
    // Drop ticks instead of queueing old frames. Only the regular observation
    // path may build a model request, after fresh permission and focus checks.
    if (sampling || capturing || awaitingApproval()) return;
    const auto focus=screen::focus();
    if (!focus || (!settling && focus!=display.origin)) return;
    const auto mask=display.barExcluded ? QRect{} : barBounds(bar);
    struct Sample { QImage image; bool protectedFocus=false; };
    auto watcher=new QFutureWatcher<Sample>(this);
    sampling=true;
    connect(watcher,&QFutureWatcher<Sample>::finished,this,[this,watcher,id,epoch,focus,settling]{
        sampling=false;
        watcher->deleteLater();
        if (epoch!=*frameEpoch || task.ticket()!=id || !valid()) return;
        const auto sample=watcher->result();
        if (sample.protectedFocus) return pauseDisplay(protectedNotice);
        if (sample.image.isNull() || screen::focus()!=focus) return;
        const auto delta=display.gate.accept(sample.image);
        if (!settling) display.stale|=delta.major;
        else if (delta.settled) observeDisplay();
    });
    watcher->setFuture(QtConcurrent::run([focus,mask,epoch,current=frameEpoch]() -> Sample {
        if (*current!=epoch) return {};
        const auto control=screen::inspectFocus(focus);
        if (control.blocked) return {{},control.protectedInput()};
        const auto size=screen::size();
        if (size.isEmpty() || screen::focus()!=focus || *current!=epoch) return {};
        auto pixels=screen::capture(QRect(QPoint{},size));
        if (pixels.isNull() || screen::focus()!=focus || screen::size()!=size) return {};
        if (!mask.isEmpty()) {
            QPainter p(&pixels);
            p.fillRect(mask,Qt::darkGray);
        }
        return {FrameGate::thumbnail(pixels)};
    }));
}

void Session::observeDisplay() {
    if (!valid()) return;
    if (inspectCenter && (screen::focus()!=display.origin || screen::size()!=display.size))
        inspectCenter.reset();
    stopFrames();
    display.stale=false;
    const auto phase=task.phase();
    const bool started=(phase==Task::Thinking || phase==Task::Verifying)
        ? task.reobserve(task.ticket()) : task.observe();
    if (!started) return finish(QStringLiteral("无法继续观察"));
    show(QStringLiteral("正在观察主屏 · 可随时点停止"));
    if (bar && GetForegroundWindow()==bar) {
        const auto prior=foreground.previous(true);
        if (!prior || prior->handle!=display.origin.window || prior->process!=display.origin.pid ||
            !prior->activate() || GetForegroundWindow()!=prior->handle)
            return pauseDisplay(QStringLiteral("对话条仍在前台，任务已保留。请先点目标应用，再点「继续」。"));
        history+=QStringLiteral("已恢复原前台窗口。请核对新画面，不要操作 HugLink 自身。\n");
    }
    display.origin=screen::focus();
    // The focus lease can be ready while Windows still composites the
    // restored window. Don't plan from the activation animation.
    const int settle=bar && !display.observations ? 250 : 40;
    QTimer::singleShot(settle,this,[this,id=task.ticket()]{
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
        if (shot.focus.protectedInput()) return pauseDisplay(protectedNotice);
        if (shot.focus.transientBlock) {
            log("hug.screen")->warn(QStringLiteral("键盘焦点暂时不可用: %1")
                .arg(shot.focus.reason.isEmpty() ? QStringLiteral("原因未知") : shot.focus.reason));
            return retryDisplay(QStringLiteral("键盘焦点暂时不可用，等待界面稳定后再观察。"));
        }
        if (shot.frame.isNull()) return retryDisplay(QStringLiteral("系统未能采集当前显示器画面，请重试"));
        if (shot.request.isEmpty()) return finish(QStringLiteral("主屏截图失败，未发送"));
        display.listed=shot.listed;
        shotView=shot.view;
        if (progress.downloads.feedback!=shot.progress.downloads.feedback)
            log("hug.screen")->info(QStringLiteral("下载核对 · ")+shot.progress.downloads.feedback);
        progress=shot.progress;
        progress.checking=false;
        display.snapshot=shot.focus;
        display.effectAction.reset();
        display.effectControl={};
        display.effectPatch={};
        display.frameHash=shot.hash;
        if (!display.openedApp.isEmpty()) {
            display.lastBatch="open:"+display.openedApp.toCaseFolded();
            display.lastFrameHash=shot.hash;
        }
        frame=shot.frame;
        if (prefs.profile().liveScreen) display.gate.reset(frame);
        ++display.observations;
        log("hug.screen")->info(QStringLiteral("主屏帧 #%1 · 屏幕 %2x%3 · 截图 %4x%5 · 请求体 %6 字节 · 控件提示 %7 个")
            .arg(display.observations).arg(shot.size.width()).arg(shot.size.height())
            .arg(shot.imageSize.width()).arg(shot.imageSize.height())
            .arg(shot.request.size()).arg(shot.listed.size()));
        emit changed();
        if (!task.thinking(id) || !valid()) return;
        if (display.agent) {
            display.agent->complete(history);
            history.clear();
        }
        send(shot.request,id);
    });
    const auto mask=display.barExcluded ? QRect{} : barBounds(bar);
    watcher->setFuture(QtConcurrent::run([focus=display.origin,p=provider,intent=goal,mask,current=frameEpoch,epoch=frameEpoch->load(),
            opened=display.openedApp,locating=display.locating,prior=history,
            last=display.effectAction,before=display.effectControl,area=display.effectPatch,expected=display.effectFocus,
            agent=display.agent,shareHints=prefs.profile().firstFrame || prefs.profile().controlHints,
            previousHash=display.frameHash,tracking=progress,
            number=++shotSerial,center=std::exchange(inspectCenter,std::nullopt)]() mutable -> Shot {
        const auto size=screen::size();
        if (size.isEmpty()) return {};
        const auto control=focus ? screen::inspectFocus(focus) : Control{};
        if (control.blocked) return {{},{},{},control,size,{}};
        const auto view=Screenshot::view(number,size,1600,center);
        QList<Node> listed;
        // Hints stay available in a magnified view too (filtered to the crop
        // and expressed in local image pixels), otherwise detail views leave
        // the model blind to option ids.
        const auto hints=shareHints ? visibleControls(focus,size,listed,number,
            view.detail ? view.bounds : QRect{}, view.detail ? view.image : QSize{}) : QString{};
        if (screen::focus()!=focus) return {{},{},{},control,size,{}};
        const auto cursor=screen::cursor();
        if (!cursor || *current!=epoch) return {{},{},{},control,size,{}};
        auto source=screen::capture(QRect(QPoint{},size));
        if (source.isNull()) return {{},{},{},control,size,{}};
        if (mask.intersects(source.rect())) {
            QPainter painter(&source);
            painter.fillRect(mask,Qt::darkGray);
        }
        if (*current!=epoch || screen::focus()!=focus || screen::size()!=size) return {};
        if (focus) {
            const auto after=screen::inspectFocus(focus);
            if (after.blocked) return {{},{},{},after,size,{}};
            if (!control.id.isEmpty() && !control.sameFocus(after))
                return {{},{},{},Control::unavailable(QStringLiteral("截图前后键盘焦点控件发生变化")),size,{}};
        }
        auto scaled=view.render(source);
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        if (!buffer.open(QIODevice::WriteOnly) || !scaled.save(&buffer,"JPEG",85)) return {source,{},{},control,size,scaled.size()};
        auto context=view.detail ? QStringLiteral("Primary display crop. ") :
            QStringLiteral("Primary display: %1x%2 physical pixels. ").arg(size.width()).arg(size.height());
        context+=view.description();
        if (!view.detail && source.rect().contains(*cursor))
            context+=QStringLiteral(" Normalized pointer: (%1,%2).")
                .arg(qRound(cursor->x()*1000.0/qMax(1,size.width()-1)))
                .arg(qRound(cursor->y()*1000.0/qMax(1,size.height()-1)));
        Evidence result=Evidence::Unknown;
        if (last) {
            if (last->kind==Kind::Type && expected==focus)
                result=verify(*last,before,control);
            if (last->kind==Kind::Click && !before.id.isEmpty() && expected &&
                screen::hit(last->point)==expected && screen::focus()==focus) {
                const auto after=screen::inspectPoint(expected,last->point);
                if (before.label==after.label) {
                    result=verify(*last,before,after);
                    if (before.same(after) && before.checked()==false && after.checked()==true) result=Evidence::Selected;
                }
            }
            if (result==Evidence::Unknown && !area.pixels.isNull() &&
                source.rect().contains(area.bounds) && !mask.intersects(area.bounds) &&
                !area.matchesDisplay(source.copy(area.bounds))) result=Evidence::ViewChanged;
            context+=QStringLiteral(" 上一步核验：")+evidenceText(result)+QStringLiteral("。请检查最新画面，不要重放未确认的输入。 ");
        }
        if (*current!=epoch || screen::focus()!=focus || screen::size()!=size) return {};
        tracking.observed(source,last,result);
        tracking.downloads.observe(intent,hints);
        context+=Tree::relationships(listed,control.id);
        context+=tracking.summary();
        const auto hash=QCryptographicHash::hash(jpeg,QCryptographicHash::Sha256);
        if (!opened.isEmpty()) {
            context+=QStringLiteral(" 已请求打开 %1。请在最新完整主屏中寻找目标窗口，不要重复启动。未看到或仍在加载时只返回 wait，获取新截图。找到后继续用户原任务。").arg(opened);
            if (locating) context+=QStringLiteral(" 进程名未确认。请用画面确认应用，先单击应用内可见的目标控件，重新观察后再输入。不要向其他窗口或系统搜索框键入。");
        }
        if (agent) {
            // Commit the real pending result only once this frame can be sent.
            if (!agent->complete(prior) && !prior.isEmpty())
                context+=QStringLiteral(" 本地观察反馈：")+prior.right(2048);
            if (!control.role.isEmpty()) context+=" Focus role: "+control.role;
            if (!previousHash.isEmpty()) context+=hash==previousHash?" Screen unchanged.":" Screen changed; verify outcome.";
            return {source,agent->request(p,jpeg,context+hints),hash,control,size,scaled.size(),listed,tracking,view};
        }
        return {source,p.request(intent,prior,jpeg,control.role,context+hints,true,true),hash,control,size,scaled.size(),listed,tracking,view};
    }));
}

void Session::finishObservation(const QString &answer,bool done) {
    if (!progress.review(goal,answer,done)) return finish(answer);
    if (display.active) return observeDisplay();
    if (target && continuous && task.redirect(task.ticket())) {
        task.selected();
        return observe();
    }
    finish(answer);
}

void Session::toolReply(const QByteArray &response) {
    const auto turn=display.agent->receive(provider.api,response,display.size,display.listed,shotView);
    progress.updatePlan(turn.progress);
    const QString turnDetail=turn.type==DesktopTurn::Input
        ? QStringLiteral("%1 项动作").arg(turn.actions.size())
        : turn.text.simplified().left(200);
    log("hug.screen")->info(QStringLiteral("模型工具结果: %1 %2").arg(turnName(turn.type), turnDetail));
    display.waitAfter=turn.waitAfter;
    if (display.openedApp.isEmpty() && turn.type!=DesktopTurn::Wait) display.waits=0;
    switch (turn.type) {
    case DesktopTurn::Error: return finish(turn.text);
    case DesktopTurn::Answer: return finishObservation(turn.text);
    case DesktopTurn::Retry:
        if (offerPreviousApp(turn.unapprovedApp)) return;
        if (turn.rejectedClick) display.needsRefocus=true;
        return retryDisplay(turn.text);
    case DesktopTurn::Wait: return waitDisplay();
    case DesktopTurn::Inspect: return lookAgain(turn.inspection);
    case DesktopTurn::Input: return submitBatch(turn.actions);
    case DesktopTurn::Mark:
        if (!task.redirect(task.ticket())) return;
        task.selected();
        display.overlay=std::make_unique<ScreenOverlay>(turn.marks);
        display.overlay->show();
        show(QStringLiteral("主屏标注 · 7 秒后清除"));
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
        if (autoInput) return commitDisplay();
        images->image=frame.copy(turn.crop).scaled(336,160,Qt::KeepAspectRatio,Qt::SmoothTransformation);
        show(proposed.preview()+QStringLiteral("\n仅允许本次操作"), true);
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
        if (turn.app) openDisplay(*turn.app,turn.text);
        return;
    }
}

void Session::openDisplay(OfficeTool tool,const QString &name) {
    log("hug.screen")->info(QStringLiteral("主屏准备打开应用: %1").arg(name));
    if (!display.openedApp.isEmpty() && display.openedApp.compare(name,Qt::CaseInsensitive)==0) {
        history+=QStringLiteral("已经请求打开该应用，未重复启动，改为获取最新主屏。\n");
        return waitDisplay();
    }
    display.waits=0;
    const auto signature="open:"+name.toCaseFolded();
    if (display.lastBatch==signature && display.lastFrameHash==display.frameHash)
        return retryDisplay(QStringLiteral("画面未变化，已阻止重复启动。请核对当前窗口。"));
    display.lastBatch=signature;
    display.lastFrameHash=display.frameHash;
    openApplication(tool,name,[this,name]{
        display.openedApp=name;
        history=QStringLiteral("已请求打开 %1，必须检查新画面确认窗口和焦点，不要重复启动。\n").arg(name);
        waitDisplay();
    });
}

void Session::waitDisplay() {
    const bool opening=!display.openedApp.isEmpty();
    if (++display.waits>(opening ? 6 : 3)) {
        if (autoInput) return retryDisplay(QStringLiteral("窗口或页面仍在加载。请检查新画面，换用明确可见的操作路径，不要重复启动应用。"));
        return pauseDisplay(opening ? QStringLiteral("仍未找到应用，请将目标窗口移到主屏后点「继续」。")
                                    : QStringLiteral("页面尚未就绪，请等加载完成后点「继续」。"));
    }
    if (!task.redirect(task.ticket())) return;
    task.selected();
    history+=QStringLiteral("已等待页面加载，重新观察。\n");
    show(opening ? QStringLiteral("正在主屏查找 %1 · %2/6").arg(display.openedApp).arg(display.waits)
                 : QStringLiteral("等待页面加载 · 停止"));
    if (prefs.profile().liveScreen) return monitorFrames(2400);
    QTimer::singleShot(900,this,[this,id=task.ticket()]{ if (task.ticket()==id && valid()) observeDisplay(); });
}

void Session::displayReply(const QByteArray &content) {
    log("hug.screen")->info(QStringLiteral("模型 JSON 回复: %1").arg(content.simplified().left(200)));
    if (screen::size()!=display.size || screen::focus()!=display.origin) {
        history+=QStringLiteral("显示器尺寸或前台窗口已变化，正在重新观察。\n");
        return observeDisplay();
    }
    if (auto done=parseAction(content,display.size); done && done->kind==Kind::Done) return finishObservation(done->preview(),true);
    const auto obj=QJsonDocument::fromJson(content).object();
    if (auto center=shotView.inspection(obj)) return lookAgain(center);
    if (obj.size()==1 && obj.value("action").toString()=="wait") return waitDisplay();
    if (!shotView.detail && obj.size()==2 && obj.value("action")=="open") {
        const auto name=obj.value(obj.contains("app") ? "app" : "text").toString();
        const auto app=authorizedApp(name,goal);
        if (!app && offerPreviousApp(name)) return;
        if (!app) return retryDisplay(QStringLiteral("请复制本轮用户原文中的应用名，不要翻译或改写。"));
        return openDisplay(app->tool,app->name);
    }
    if (display.openedApp.isEmpty()) display.waits=0;
    auto actions=parseScreenActions(content,display.size,display.imageSize,display.listed,shotView);
    if (actions.isEmpty() && containsClick(obj.contains("actions") ? obj.value("actions").toArray() : QJsonArray{obj}))
        display.needsRefocus=true;
    submitBatch(std::move(actions));
}

void Session::submitBatch(Actions actions) {
    // Validate the entire model response before selecting a safe prefix.
    // The duplicate guard must compare what we can actually deliver.
    if (!validScreenActions(actions,display.size)) actions.clear();
    // The click itself already positions the pointer. A redundant hover can
    // open menus, replace the intended peer and consume an observation.
    if (actions.size()>=2 && actions.first().kind==Kind::Move && actions.at(1).clicks() &&
        actions.first().point==actions.at(1).point) actions.removeFirst();
    for (int i=1;i<actions.size();++i) {
        if (!prefs.profile().liveScreen || !canChain(actions.at(i-1),actions.at(i))) {
            actions.resize(i);
            history+=QStringLiteral("后续步骤需要新画面，已丢弃未执行的队列。\n");
            break;
        }
    }
    display.actions=std::move(actions);
    if (display.actions.isEmpty()) return retryDisplay(QStringLiteral("整批动作无效，未执行。请核对动作格式和坐标范围。"));
    QStringList signature;
    for (const auto &a:display.actions) signature<<screenPreview(a);
    const auto batch=signature.join('\n');
    if (display.lastBatch==batch && display.lastFrameHash==display.frameHash)
        return retryDisplay(QStringLiteral("画面没有变化，已阻止重复提交。请检查结果或换一种方式。"));
    if (progress.repeatedScroll(display.actions.last()))
        return retryDisplay(QStringLiteral("已阻止重复滚动。请先处理当前画面，核对滚动区域或说明受阻原因。"));
    for (const auto &action:std::as_const(display.actions)) {
        const auto warning=progress.loopWarning(action);
        if (!warning.isEmpty()) {
            if (action.clicks()) display.needsRefocus=true;
            return retryDisplay(warning,true);
        }
    }
    // A proposed batch may fail validation before any input is sent. Only
    // committed input belongs in the replay guard.
    display.batch=batch;
    display.index=0;
    log("hug.screen")->info(QStringLiteral("接受动作批次: %1 项 · %2")
        .arg(display.actions.size()).arg(signature.join(QStringLiteral(" / ")).left(300)));
    advanceDisplay();
}

void Session::pause() {
    if (canPause()) pauseDisplay(QStringLiteral("已暂停。你可以手动操作，点「继续」后重新观察主屏。"));
}

void Session::pauseDisplay(const QString &reason) {
    log("hug.screen")->warn(QStringLiteral("任务暂停: %1").arg(reason.simplified().left(300)));
    task.pauseDisplay();
    browserCandidate.reset();
    pendingApp.reset();
    stopFrames();
    abortRequest();
    display.overlay.reset();
    display.gate={};
    inspectCenter.reset();
    shotView={};
    lookRequests=0;
    progress.resetView();
    display.resuming=false;
    display.effectAction.reset();
    display.effectControl={};
    display.effectPatch={};
    display.listed.clear();
    display.staleTurns=0;
    display.waitAfter=false;
    failureReason.clear();
    failureStreak=0;
    guard.stop();
    pauseStart=budget.elapsed();
    windowEffect.reset();
    windowNode.reset();
    observed={};
    display.actions.clear();
    display.clicked={};
    display.snapshot={};
    proposed={}; baseline={}; patch={}; endPatch={}; frame={}; images->image={};
    history+=QStringLiteral("任务已暂停，已提交的输入可能部分生效。继续后请先核对最新画面，不要重放旧步骤。\n");
    show(reason);
}

void Session::resume() {
    if (!paused()) return;
    if (capturing) {
        QTimer::singleShot(100,this,[this,id=task.ticket()]{
            if (task.ticket()==id && paused()) resume();
        });
        return;
    }
    deadline=deadline ? deadline+budget.elapsed()-pauseStart : budget.elapsed()+prefs.profile().taskMinutes*60000LL;
    if (!display.active) {
        guard.start();
        if (nextPlanStep>=0) {
            task.plan();
            if (task.beginRun(task.ticket())) runStep(task.ticket(),std::exchange(nextPlanStep,-1));
            return;
        }
        if (office()) {
            task.plan();
            show(QStringLiteral("正在重新规划任务…"));
            return planTurn(task.ticket());
        }
        // Retain the original pinned window scope. Never restore a pending input.
        if (target) scope[activeWindow].title=target->title;
        releaseSource();
        task.start();
        return switchTo(activeWindow);
    }
    // Clicking Continue can foreground our own bar. Return to the user's
    // last window, not a stale handle saved before manual intervention.
    if (bar && GetForegroundWindow()==bar) {
        if (auto last=foreground.previous(true)) last->activate();
    }
    if (!task.resumeDisplay()) return;
    log("hug.screen")->info(QStringLiteral("用户点击继续，等待输入静默后重新观察"));
    const auto quiet=display.quietMs;
    syncInput();
    display.quietUntil=budget.elapsed()+qMax(quiet,display.quietMs);
    display.resuming=true;
    display.networkRetries=0;
    if (!display.watching) {
        display.resuming=false;
        task.start();
        guard.start();
        return readyDisplay(40);
    }
    display.waits=0;
    guard.start();
    show(QStringLiteral("正在重新确认当前窗口…"));
    waitForResume(60);
}

void Session::waitForResume(int attempts) {
    if (!valid()) return;
    const bool inputActive=budget.elapsed()<display.quietUntil || screen::held();
    const bool barActive=bar && GetForegroundWindow()==bar;
    if (inputActive || capturing || barActive || !screen::focus()) {
        if (!attempts) {
            if (inputActive) return pauseDisplay(QStringLiteral("仍检测到输入，请松开按键并停止移动鼠标，再点「继续」。"));
            if (capturing) return pauseDisplay(QStringLiteral("上次画面检查尚未结束，请稍后点「继续」。"));
            return pauseDisplay(barActive ? QStringLiteral("对话条仍在前台，请先点目标窗口，再点「继续」。")
                                          : QStringLiteral("未能确认目标窗口，请切回目标应用并松开按键，再点「继续」。"));
        }
        QTimer::singleShot(60,this,[this,attempts,id=task.ticket()] {
            if (task.ticket()==id) waitForResume(attempts-1);
        });
        return;
    }
    display.resuming=false;
    observeDisplay();
}

void Session::retryDisplay(const QString &reason,bool repeatedTarget) {
    if (!valid()) return;
    auto key=reason.simplified();
    // The current image number changes on every retry of the same invalid command.
    if (shotView.serial>0) key.replace(shotView.id(),QStringLiteral("s#"));
    if (key==failureReason) ++failureStreak;
    else { failureReason=key; failureStreak=1; }
    if (failureStreak>=3 && repeatedTarget)
        return pauseDisplay(QStringLiteral("多次定位同一目标受阻，已保留进度。请核对界面后继续。\n")+reason);
    if (autoInput && failureStreak>=6) {
        const int count=failureStreak;
        failureReason.clear();
        failureStreak=0;
        log("hug.session")->warn(QStringLiteral("同一失败连续 %1 次，自动停止: %2").arg(count).arg(key.left(200)));
        return finish(QStringLiteral("同一原因连续失败 %1 次，已自动停止以避免继续无效重试：%2").arg(count).arg(reason));
    }
    if (!task.repair(task.ticket(),autoInput)) {
        if (!autoInput) return pauseDisplay(reason+QStringLiteral("\n请检查目标窗口，准备好后点「继续」。"));
        return finish(QStringLiteral("任务状态已改变，未执行旧动作。"));
    }
    const int attempt=task.repairCount();
    progress.lastFailure=reason;
    if (autoInput && task.recoveryExhausted())
        return pauseDisplay(QStringLiteral("连续 %1 次重新规划仍未提交有效操作，已暂停。请核对目标后继续。\n").arg(attempt)+reason);
    log("hug.screen")->warn(QStringLiteral("重新规划 #%1: %2").arg(attempt).arg(reason.simplified().left(300)));
    // A rejected click never transferred focus. Don't allow the next turn
    // to type into whichever editor happened to be focused before the click.
    if (display.index<display.actions.size() && proposed.clicks())
        display.needsRefocus=true;
    history+=QStringLiteral("第 %1 次重新规划，失败原因：").arg(attempt)+reason+'\n';
    if (autoInput && attempt>1)
        history+=QStringLiteral("连续定位失败。请根据新画面换用可验证的其他路径，不要重试旧坐标或在附近盲点。\n");
    // The goal and confirmed progress are separate from transient diagnostics.
    if (history.size()>8192) history.remove(0,history.indexOf('\n',history.size()-8192)+1);
    frame={}; display.actions.clear(); display.clicked={}; images->image={};
    proposed={}; baseline={}; patch={}; endPatch={};
    show(autoInput ? QStringLiteral("正在自动重新定位 · 第 %1 次 · %2").arg(attempt).arg(reason)
                   : QStringLiteral("正在重新观察 %1/2 · %2").arg(attempt).arg(reason));
    QTimer::singleShot(task.recoveryDelayMs(),this,[this,id=task.ticket()]{
        if (task.ticket()==id && valid()) observeDisplay();
    });
}

void Session::advanceDisplay() {
    if (!valid()) return;
    if (display.index>=display.actions.size()) return observeDisplay();
    if (display.index && (screen::size()!=display.size || (proposed.kind==Kind::Move && screen::focus()!=display.origin))) {
        display.actions.clear();
        history+=QStringLiteral("同批动作间前台或屏幕已改变，未执行剩余步骤。\n");
        return observeDisplay();
    }
    if (display.index && proposed.kind==Kind::Move && screen::cursor()!=display.cursor)
        return finish(QStringLiteral("光标已被移动，剩余动作未执行"));
    if (task.phase()!=Task::Thinking && !task.nextStep()) return finish(QStringLiteral("动作已过期"));
    proposed=display.actions.at(display.index);
    if (proposed.clicks() && hugLinkEntry(proposed.targetLabel))
        return retryDisplay(QStringLiteral("禁止操作 HugLink 自身，请回到原任务。"));
    if (display.needsRefocus && proposed.kind==Kind::Type)
        return retryDisplay(QStringLiteral("上次点击未执行，未输入。请先单击目标输入框，再观察新画面并确认焦点。"));
    if (display.locating && proposed.kind!=Kind::Click && proposed.kind!=Kind::Move) {
        display.actions.clear();
        log("hug.screen")->info(QStringLiteral("目标应用尚未确认，暂不执行该动作，改为等待新画面: %1").arg(screenPreview(proposed)));
        history+=QStringLiteral("尚未确认目标窗口，未提交输入。请先单击可见目标控件或等待下一张主屏截图。\n");
        return waitDisplay();
    }
    display.expectedControl.clear();
    display.expectedBounds={};
    if (proposed.clicks() && (proposed.reference || !proposed.targetLabel.isEmpty())) {
        // Never snap to the nearest button. Only center an unambiguous match
        // already under the proposed point in this frame's filtered hints.
        const Node *match=nullptr;
        bool listed=false;
        for (const auto &node:std::as_const(display.listed)) {
            if (proposed.reference && proposed.reference!=node.reference) continue;
            if (node.name.simplified()!=proposed.targetLabel) continue;
            listed=true;
            if (!node.bounds.contains(proposed.point)) continue;
            if (match) return retryDisplay(QStringLiteral("同名控件重叠，未点击。请换用明确的目标。"));
            match=&node;
        }
        if ((listed || proposed.reference) && !match) return retryDisplay(QStringLiteral("坐标落在目标控件之外，未点击。请核对控件提示中的坐标。"));
        if (match) {
            proposed.point=match->bounds.center();
            display.expectedControl=match->runtime;
            display.expectedBounds=match->bounds;
        }
    }
    preview=screenPreview(proposed);
    baseline={}; patch={}; endPatch={}; images->image={};
    display.targetRetries=2;
    display.offset=0;
    const auto focus=screen::focus();
    if (proposed.pointer()) {
        if (focus!=display.origin || screen::size()!=display.size)
            return retryDisplay(QStringLiteral("定位后前台窗口或屏幕尺寸已变化，未执行，请重新观察。"));
        if (!clearPointerPath()) return;
        display.destination=screen::hit(proposed.point);
        if (!display.destination && proposed.kind!=Kind::Move)
            return retryDisplay(QStringLiteral("目标点被遮挡或暂时不可用，未点击，请重新定位。"));
        if (proposed.kind==Kind::Scroll && !screen::canScroll(focus,display.destination))
            return retryDisplay(QStringLiteral("滚轮可能发往其他窗口，未滚动。请先确认目标窗口焦点并观察新画面。"));
        // A clock, animation or a different batch suffix can defeat the full
        // JPEG replay check. Compare the last actual click's local area too.
        if (proposed.clicks() && display.destination==display.lastClickWindow && !display.lastClick.pixels.isNull()) {
            const auto &last=display.lastClick;
            const auto delta=proposed.point-(last.bounds.topLeft()+last.center);
            if (delta.manhattanLength()<=12 && last.matchesDisplay(frame.copy(last.bounds)))
                return retryDisplay(QStringLiteral("上次点击处没有变化，已阻止在附近重复试点。请等待、找其他明确的控件或向用户确认。"));
        }
        if (proposed.kind==Kind::Drag) {
            display.end=screen::hit(proposed.end);
            if (!display.end) return finish(QStringLiteral("拖拽终点不可用"));
        }
        if (proposed.kind!=Kind::Move) {
            patch=Patch::around(frame,proposed.point);
            if (proposed.kind==Kind::Drag) endPatch=Patch::around(frame,proposed.end);
        }
        display.origin=focus;
        if (!proposed.clicks()) return reviewDisplay();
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
    auto watcher=new QFutureWatcher<PointerCheck>(this);
    connect(watcher,&QFutureWatcher<PointerCheck>::finished,this,[this,watcher,id=task.ticket()]{
        watcher->deleteLater(); capturing=false;
        if (!task.thinking(id) || !valid()) return;
        const auto check=watcher->result();
        targetChecked(id,check.control,check.center);
    });
    watcher->setFuture(QtConcurrent::run([focus,a=proposed,dest=display.destination,size=display.size]() -> PointerCheck {
        if (!a.clicks()) return {screen::inspectFocus(focus),{}};
        const auto original=screen::inspectPoint(dest,a.point);
        if (a.kind==Kind::Click && a.normalizedPoint && a.targetLabel.isEmpty()) {
            const auto center=original.clickCenter(a.point,size);
            if (center && *center!=a.point && screen::hit(*center)==dest) {
                const auto atCenter=screen::inspectPoint(dest,*center);
                if (original.stable(atCenter) && original.screenBounds==atCenter.screenBounds)
                    return {atCenter,center};
            }
        }
        return {original,{}};
    }));
}

void Session::recheckTarget(quint64 id,std::optional<QPoint> center) {
    capturing=true;
    auto watcher=new QFutureWatcher<Control>(this);
    connect(watcher,&QFutureWatcher<Control>::finished,this,[this,watcher,id,center]{
        watcher->deleteLater(); capturing=false;
        if (!task.thinking(id) || !valid()) return;
        targetChecked(id,watcher->result(),center);
    });
    const auto dest=display.destination;
    const auto point=proposed.point;
    watcher->setFuture(QtConcurrent::run([dest,point]{ return screen::inspectPoint(dest,point); }));
}

void Session::targetChecked(quint64 id,const Control &control,std::optional<QPoint> center) {
    baseline=control;
    if (display.origin!=screen::focus() || screen::size()!=display.size) {
        history+=QStringLiteral("显示器或前台窗口已变化，正在重新观察。\n");
        return observeDisplay();
    }
    if (proposed.clicks() && screen::hit(proposed.point)!=display.destination)
        return retryDisplay(QStringLiteral("目标窗口已变化，未点击，请重新定位。"));
    if (baseline.protectedInput()) return pauseDisplay(protectedNotice);
    if (proposed.clicks() && hugLinkEntry(baseline.label))
        return retryDisplay(QStringLiteral("落点是 HugLink 自身入口，未点击。请根据原任务重新定位。"));
    if (baseline.blocked)
        return retryDisplay(QStringLiteral("目标控件暂不可用，未执行该步骤及后续动作。请根据新画面重新定位或等待加载，继续原任务。"));
    const auto warning=progress.checkTarget(proposed,baseline);
    if (!warning.isEmpty()) return retryDisplay(warning,true);
    bool refined=false;
    if (!display.expectedControl.isEmpty()) {
        const bool sameWindow=display.destination.window==display.origin.window &&
                              display.destination.pid==display.origin.pid;
        const bool exact=sameWindow && baseline.id==display.expectedControl;
        // An overlapping sticky header may be wholly inside a row's bounds.
        refined=!exact && !proposed.targetLabel.isEmpty() && sameWindow &&
                baseline.childOf(display.expectedControl,proposed.targetLabel,display.expectedBounds,proposed.point);
        if (!exact && !refined) {
            if (autoInput && display.targetRetries>0) {
                --display.targetRetries;
                log("hug.screen")->info(QStringLiteral("点击前控件身份暂不一致，重试 · 期望 %1 区域 %2,%3 %4x%5 · 实际 %6/%7「%8」区域 %9,%10 %11x%12")
                    .arg(display.expectedControl.left(32))
                    .arg(display.expectedBounds.x()).arg(display.expectedBounds.y())
                    .arg(display.expectedBounds.width()).arg(display.expectedBounds.height())
                    .arg(baseline.role, baseline.id.left(32), baseline.label.left(40))
                    .arg(baseline.screenBounds.x()).arg(baseline.screenBounds.y())
                    .arg(baseline.screenBounds.width()).arg(baseline.screenBounds.height()));
                QTimer::singleShot(120,this,[this,id,center]{
                    if (task.thinking(id) && valid()) recheckTarget(id,center);
                });
                return;
            }
            log("hug.screen")->warn(QStringLiteral("目标控件身份已变化，未点击 · 期望 %1 区域 %2,%3 %4x%5 · 实际 %6/%7「%8」区域 %9,%10 %11x%12")
                .arg(display.expectedControl.left(32))
                .arg(display.expectedBounds.x()).arg(display.expectedBounds.y())
                .arg(display.expectedBounds.width()).arg(display.expectedBounds.height())
                .arg(baseline.role, baseline.id.left(32), baseline.label.left(40))
                .arg(baseline.screenBounds.x()).arg(baseline.screenBounds.y())
                .arg(baseline.screenBounds.width()).arg(baseline.screenBounds.height()));
            return retryDisplay(QStringLiteral("目标控件身份已变化，未点击，请根据新截图定位。"));
        }
        if (refined)
            log("hug.screen")->info(QStringLiteral("点击前命中提示控件的子元素，身份关系一致 · 期望 %1 区域 %2,%3 %4x%5 · 实际 %6/%7「%8」区域 %9,%10 %11x%12")
                .arg(display.expectedControl.left(32))
                .arg(display.expectedBounds.x()).arg(display.expectedBounds.y())
                .arg(display.expectedBounds.width()).arg(display.expectedBounds.height())
                .arg(baseline.role, baseline.id.left(32), baseline.label.left(40))
                .arg(baseline.screenBounds.x()).arg(baseline.screenBounds.y())
                .arg(baseline.screenBounds.width()).arg(baseline.screenBounds.height()));
    }
    if (!refined && !proposed.targetLabel.isEmpty() && baseline.label.simplified()!=proposed.targetLabel)
        return retryDisplay(QStringLiteral("坐标处的控件名称与目标不符，未点击。请用最新控件 id。纯视觉定位时仅提供坐标，不要把描述写进 target，不要在附近试点。"));
    if (proposed.reference) {
        const auto it=std::find_if(display.listed.cbegin(),display.listed.cend(),
            [this](const Node &n){return n.reference==proposed.reference;});
        if (it==display.listed.cend() || (!refined && it->role!=baseline.role) ||
            (it->option() && (refined || baseline.checked()!=false)))
            return retryDisplay(QStringLiteral("目标类型或选中状态已改变，未再次点击。请按新画面继续。"));
    }
    if (center) {
        if (screen::hit(*center)!=display.destination)
            return retryDisplay(QStringLiteral("控件中心已被遮挡，未点击。请重新观察。"));
        proposed.point=*center;
        if (!clearPointerPath()) return;
        const auto &last=display.lastClick;
        if (display.destination==display.lastClickWindow && !last.pixels.isNull() &&
            (proposed.point-last.bounds.topLeft()-last.center).manhattanLength()<=12 &&
            last.matchesDisplay(frame.copy(last.bounds)))
            return retryDisplay(QStringLiteral("控件中心没有变化，已阻止重复点击。请核对结果。"));
        preview=screenPreview(proposed);
        patch=Patch::around(frame,proposed.point);
    }
    // On downscaled desktops an unbound visual click may miss a small
    // target by a whole row. Ask for fresh detail before moving at all.
    if (autoInput && proposed.kind==Kind::Click && proposed.normalizedPoint &&
        proposed.targetLabel.isEmpty() && !shotView.detail && shotView.source!=shotView.image &&
        (baseline.id.isEmpty() || baseline.role=="pane" || baseline.role=="window" ||
         baseline.role=="document" || baseline.role=="control")) {
        display.actions.clear();
        history+=QStringLiteral("缩略图落点没有明确控件，鼠标尚未移动。请在新局部图中用截图编号和图内像素定位目标，找不到则 wait 返回全屏。\n");
        return lookAgain(proposed.point);
    }
    if (!proposed.pointer() && display.index && display.effectAction &&
        (display.effectAction->kind==Kind::Click || display.effectAction->kind==Kind::Press)) {
        const auto &prior=display.effectControl;
        if (!baseline.focused || (baseline.role!="edit" && baseline.role!="document") ||
            !prior.same(baseline) || (prior.value && prior.value!=baseline.value)) {
            display.actions.clear();
            log("hug.screen")->info(QStringLiteral("同批输入前无法确认编辑控件或焦点，重新观察，未执行: %1").arg(screenPreview(proposed)));
            history+=QStringLiteral("无法确认同批输入的编辑控件，未输入，请重新核对焦点。\n");
            return observeDisplay();
        }
    }
    if (!proposed.pointer() && !display.effectAction && !display.snapshot.id.isEmpty() && !display.snapshot.sameFocus(baseline)) {
        log("hug.screen")->info(QStringLiteral("观察后输入控件或焦点已变化，重新观察，未执行: %1").arg(screenPreview(proposed)));
        history+=QStringLiteral("输入框内容已变化，正在重新观察。\n");
        return observeDisplay();
    }
    if (prefs.profile().verifyClicks && autoInput && proposed.clicks()) {
        const auto jpeg=markedObservation(frame,proposed.point);
        if (jpeg.isEmpty()) return retryDisplay(QStringLiteral("无法复核点击落点，未执行"));
        show(QStringLiteral("正在核对点击位置 · 未点击"));
        QJsonArray earlier;
        for (const auto &turn:conversation) earlier.append(turn.toObject().value("user"));
        return send(provider.pointCheck(goal,preview,jpeg,earlier),id,true);
    }
    reviewDisplay();
}

void Session::reviewDisplay() {
    if (!task.propose(task.ticket(),proposed)) return finish(QStringLiteral("动作已过期"));
    if (autoInput) return commitDisplay();
    if (!patch.pixels.isNull()) images->image=patch.marked();
    log("hug.screen")->info(QStringLiteral("等待批准: %1").arg(preview.simplified().left(200)));
    show(QStringLiteral("主屏 %1/%2 · %3\n请在对话条点击批准或停止").arg(display.index+1).arg(display.actions.size()).arg(preview), true);
}

void Session::commitDisplay() {
    if (!valid() || !task.consume(task.ticket())) return;
    log("hug.screen")->info(QStringLiteral("提交主屏动作: %1").arg(preview.simplified().left(200)));
    images->image={};
    if (needsApproval) show(QStringLiteral("已批准 · 正在复核目标"));
    const auto id=task.ticket();
    if (screen::size()!=display.size || display.origin!=screen::focus()) {
        history+=QStringLiteral("显示器或前台窗口已变化，正在重新观察。\n");
        return observeDisplay();
    }
    if (proposed.kind==Kind::CopyRegion) {
        // Use the frame that produced the action, never a later desktop frame.
        auto clipboard=QGuiApplication::clipboard();
        const auto crop=frame.copy(QRect(proposed.point,proposed.end));
        if (!clipboard || crop.isNull()) return finish(QStringLiteral("无法读取预览区域"));
        clipboard->setImage(crop);
        if (task.phase()!=Task::Verifying) return;
        if (id!=task.ticket() || !valid()) return;
        history=QStringLiteral("已向系统剪贴板提交截图区域，未粘贴。");
        task.review(id,Evidence::Unknown,false);
        return observeDisplay();
    }
    if (proposed.pointer()) {
        // The approval preview may have enlarged the bar since planning.
        if (!clearPointerPath()) return;
        // Scrolling only needs the same target window; give dynamic page content
        // a little longer to settle before treating it as a moved target.
        const int attempts=proposed.kind==Kind::Scroll ? 5 : 2;
        QTimer::singleShot(0,this,[this,id,attempts]{ verifyPointer(id,attempts); });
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
        if (now.protectedInput()) return pauseDisplay(protectedNotice);
        if (now.blocked || (!baseline.id.isEmpty() && !baseline.sameFocus(now)) ||
            (baseline.id.isEmpty() && now.id!=baseline.id))
            return retryDisplay(QStringLiteral("输入目标已变化，未输入。请核对新画面，先定位正确输入框再继续。"));
        injectDisplay();
    });
    watcher->setFuture(QtConcurrent::run([focus=display.origin]{return screen::inspectFocus(focus);}));
}

void Session::verifyPointer(quint64 id,int retries) {
    if (task.ticket()!=id || !valid()) return;
    if (screen::size()!=display.size || display.origin!=screen::focus()) {
        history+=QStringLiteral("显示器或前台窗口已变化，正在重新观察。\n");
        return observeDisplay();
    }
    if (proposed.kind!=Kind::Move) {
        if (patch.pixels.isNull() || (proposed.kind==Kind::Drag && endPatch.pixels.isNull()))
            return retryDisplay(QStringLiteral("无法核对目标区域，未执行指针动作"));
        if (!samePatch(patch) || !samePatch(endPatch)) {
            // Compare every sample with the original observation, not with
            // another potentially stale sample. Never approve a moved target.
            if (retries) return QTimer::singleShot(160,this,[this,id,retries]{ verifyPointer(id,retries-1); });
            return retryDisplay(QStringLiteral("主屏目标区域已变化，未执行指针动作，请根据新截图重新定位"));
        }
    }
    if (screen::held()) return finish(QStringLiteral("检测到按键或鼠标按钮按下，未执行指针动作"));
    const auto start=screen::cursor();
    if (!start || !QRect(QPoint{},display.size).contains(*start))
        return pauseDisplay(QStringLiteral("请把鼠标移回主屏，再点「继续」。"));
    display.cursor=*start;
    const int speed=prefs.profile().pointerSpeed;
    const bool direct=speed==PointerMotion::Balanced && (proposed.clicks() || proposed.kind==Kind::Scroll);
    display.motion=PointerMotion::plan(*start,proposed.point,direct ? PointerMotion::Instant : speed,GetDpiForSystem()/96.0);
    display.moving.start();
    movePointer(id);
}

void Session::movePointer(quint64 id) {
    if (task.ticket()!=id || task.phase()!=Task::Verifying || !valid()) return;
    if (screen::held() || screen::cursor()!=display.cursor)
        return pauseDisplay(QStringLiteral("你已接管鼠标，剩余动作已取消。"));
    if (screen::size()!=display.size || screen::focus()!=display.origin)
        return retryDisplay(QStringLiteral("指针移动期间窗口或显示器变化，已取消本次操作。"));
    const auto elapsed=display.moving.elapsed();
    const auto next=display.motion.position(elapsed);
    if (next!=display.cursor) {
        if (!screen::move(next)) return finish(QStringLiteral("光标未能精确到达目标点"));
        syncInput();
        display.cursor=next;
    }
    if (elapsed<display.motion.durationMs) {
        const int remaining=display.motion.durationMs-int(elapsed);
        QTimer::singleShot(qMin(12,remaining),Qt::PreciseTimer,this,[this,id]{ movePointer(id); });
        return;
    }
    QTimer::singleShot(proposed.clicks() ? 90 : 18,this,[this,id]{
        if (task.ticket()!=id || !valid()) return;
        if (proposed.clicks()) return verifyHoveredClick(id,5);
        if (proposed.kind!=Kind::Move && (!samePatch(patch) || !samePatch(endPatch)))
            return retryDisplay(QStringLiteral("指针到达后操作区域已改变，未滚动或拖拽。"));
        injectDisplay();
    });
}

void Session::verifyHoveredClick(quint64 id,int retries,QImage prior,Control candidate) {
    // Hover can replace a row or reveal another button inside the same HWND.
    // Re-read UIA off the event loop, then check live pixels before mouse-down.
    if (screen::cursor()!=proposed.point || screen::held())
        return finish(QStringLiteral("光标或按键已被接管，未点击"));
    capturing=true;
    auto watcher=new QFutureWatcher<Control>(this);
    connect(watcher,&QFutureWatcher<Control>::finished,this,[this,watcher,id,retries,prior,candidate]{
        watcher->deleteLater();
        capturing=false;
        if (task.ticket()!=id || !valid()) return;
        const auto now=watcher->result();
        if (screen::cursor()!=proposed.point || screen::held())
            return finish(QStringLiteral("光标或按键已被接管，未点击"));
        if (now.protectedInput()) return pauseDisplay(protectedNotice);
        if (hugLinkEntry(now.label))
            return retryDisplay(QStringLiteral("悬停后命中 HugLink 自身入口，未点击。"));
        if (screen::focus()!=display.origin || screen::size()!=display.size ||
            screen::hit(proposed.point)!=display.destination)
            return retryDisplay(QStringLiteral("悬停后目标窗口已变化，未点击。请重新定位。"));
        const bool samePeer=exactHoverPeer(baseline,now);
        const bool nestedPeer=!samePeer && nestedHoverPeer(baseline,now,proposed.point);
        const auto warning=progress.checkTarget(proposed,now);
        if (!warning.isEmpty()) return retryDisplay(warning,true);
        if (autoInput && proposed.kind==Kind::Click && display.expectedControl.isEmpty() &&
            proposed.targetLabel.isEmpty() && baseline.revealsEditor(now,proposed.point)) {
            const auto crop=screen::capture(patch.bounds);
            if (!crop.isNull() && prior==crop && exactHoverPeer(candidate,now) && candidate.ancestors==now.ancestors &&
                (patch.matchesDisplay(crop) || patch.mildHover(crop))) {
                log("hug.screen")->info(QStringLiteral("文本与编辑控件层级一致，两次复核稳定，允许原位点击"));
                baseline=now;
                return injectDisplay();
            }
            if (!retries) return retryDisplay(QStringLiteral("编辑区域尚未稳定，未点击。请核对新画面。"));
            QTimer::singleShot(140,this,[this,id,retries,crop,now]{
                if (task.ticket()==id && valid()) verifyHoveredClick(id,retries-1,crop,now);
            });
            return;
        }
        const auto describe=[&](const Control &c){
            return QStringLiteral("%1/%2「%3」 区域 %4,%5 %6x%7")
                .arg(c.role,c.id.left(32),c.label.left(40))
                .arg(c.screenBounds.x()).arg(c.screenBounds.y())
                .arg(c.screenBounds.width()).arg(c.screenBounds.height());
        };
        const bool covered=!display.expectedControl.isEmpty() && now.id!=display.expectedControl &&
            !now.childOf(display.expectedControl,proposed.targetLabel,display.expectedBounds,proposed.point);
        if (now.blocked || covered || (!samePeer && !nestedPeer)) {
            // Hover can briefly rebuild a UIA peer. Only the original identity
            // (or a container-to-child refinement) can pass.
            if (autoInput && retries>0) {
                QTimer::singleShot(120,this,[this,id,retries]{
                    if (task.ticket()==id && valid()) verifyHoveredClick(id,retries-1);
                });
                return;
            }
            log("hug.screen")->warn(QStringLiteral("悬停后控件身份变化，未点击 · 原 %1 现 %2%3")
                .arg(describe(baseline),describe(now),
                     now.blocked && !now.reason.isEmpty() ? QStringLiteral(" · ")+now.reason : QString()));
            return retryDisplay(QStringLiteral("悬停后目标控件已变化，未点击。请核对最新画面。"));
        }
        if (nestedPeer)
            log("hug.screen")->info(QStringLiteral("悬停后控件由容器细化为子元素，身份关系一致 · 原 %1 → 现 %2")
                .arg(describe(baseline),describe(now)));
        const auto crop=screen::capture(patch.bounds);
        if (patch.matchesDisplay(crop)) return injectDisplay();

        // A page may animate a CSS transition or change its hover styling.
        // Keep sampling until the picture holds still for two consecutive
        // frames. With the exact same UIA peer the pixel difference is then
        // treated as styling, not as new content; a parent-to-child refinement
        // additionally has to remain a mild colour change.
        const bool stableSample=!prior.isNull() && prior==crop;
        if (stableSample && samePeer) {
            log("hug.screen")->info(QStringLiteral("悬停后控件身份稳定且连续帧一致，允许点击 · %1").arg(describe(now)));
            return injectDisplay();
        }
        if (stableSample && nestedPeer && patch.mildHover(crop)) {
            log("hug.screen")->info(QStringLiteral("悬停后控件细化为子元素且画面稳定为轻微变化，允许点击 · %1").arg(describe(now)));
            return injectDisplay();
        }
        if (retries>0) {
            QTimer::singleShot(140,this,[this,id,retries,crop]{
                if (task.ticket()==id && valid()) verifyHoveredClick(id,retries-1,crop);
            });
            return;
        }
        log("hug.screen")->warn(QStringLiteral("悬停校验失败，未点击 · 原 %1 现 %2 · 身份稳定 %3 身份细化 %4 轻微变化 %5 连续帧一致 %6")
            .arg(describe(baseline),describe(now),
                 samePeer ? QStringLiteral("是") : QStringLiteral("否"),
                 nestedPeer ? QStringLiteral("是") : QStringLiteral("否"),
                 patch.mildHover(crop) ? QStringLiteral("是") : QStringLiteral("否"),
                 stableSample ? QStringLiteral("是") : QStringLiteral("否")));
        retryDisplay(QStringLiteral("悬停后目标控件附近的画面仍有变化，未点击。请核对最新画面。"));
    });
    watcher->setFuture(QtConcurrent::run([dest=display.destination,point=proposed.point]{
        return screen::inspectPoint(dest,point);
    }));
}

void Session::injectDisplay() {
    Action step=proposed;
    if (screen::size()!=display.size || display.origin!=screen::focus()) {
        display.actions.clear();
        history+=QStringLiteral("显示器或前台窗口已变化，正在重新观察。\n");
        return observeDisplay();
    }
    if (step.pointer()) {
        if (step.kind==Kind::Scroll && !screen::canScroll(display.origin,display.destination))
            return retryDisplay(QStringLiteral("滚轮接收窗口已变化，未滚动。"));
        if (step.kind!=Kind::Move && screen::hit(step.point)!=display.destination)
            return retryDisplay(QStringLiteral("目标窗口已变化，正在重新定位"));
        // verifyPointer already moved the cursor. Never override a user's
        // movement during the short hover delay before injection.
        if (screen::cursor()!=step.point || screen::held())
            return finish(QStringLiteral("光标或按键已被接管，剩余动作未执行"));
        if (step.kind==Kind::Drag && screen::hit(step.end)!=display.end)
            return retryDisplay(QStringLiteral("拖拽终点窗口已变化，正在重新定位"));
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
    syncInput();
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
    progress.clicked(proposed,baseline);
    lookRequests=0;
    failureReason.clear();
    failureStreak=0;
    if (proposed.kind==Kind::Click) display.needsRefocus=false;
    if (proposed.kind!=Kind::Move) {
        display.effectAction=proposed;
        display.effectPatch=patch;
        display.effectControl=baseline;
        display.effectFocus=proposed.pointer() ? display.destination : display.origin;
    }
    ++display.submitted;
    ++display.index;
    const auto id=task.ticket();
    if (proposed.kind!=Kind::Move) {
        task.inputSubmitted(id);
        display.lastClick=proposed.clicks() ? patch : Patch{};
        display.lastClickWindow=display.destination;
        display.openedApp.clear();
        display.waits=0;
        if (display.locating) {
            display.locating=false;
            display.actions.clear();
            history+=QStringLiteral("已单击目标，后续动作未执行，请先检查新画面和焦点。\n");
        }
    }
    if (proposed.kind!=Kind::Move || display.index==display.actions.size()) {
        display.lastBatch=display.batch;
        display.lastFrameHash=display.frameHash;
    }
    log("hug.screen")->info(QStringLiteral("主屏已提交动作 #%1: %2").arg(display.submitted).arg(preview.simplified().left(200)));
    task.review(id,Evidence::Unknown,false);
    history+=QStringLiteral("已提交，需核对画面：")+preview+'\n';
    display.clicked={};
    if (proposed.clicks())
        display.clicked=display.destination;
    else display.clicked=display.origin;
    if (display.index>=display.actions.size()) { frame={}; display.clicked={}; }
    show(QStringLiteral("主屏已提交 %1 步 · 可随时点停止").arg(display.submitted));
    const int delay=display.index<display.actions.size() ? 120 : (display.waitAfter ? 900 : 250);
    if (prefs.profile().liveScreen && display.index>=display.actions.size())
        return monitorFrames(display.waitAfter ? 2400 : 1000);
    if (delay==900) history+=QStringLiteral("批次结束后已等待加载。\n");
    QTimer::singleShot(delay,this,[this,id]{
        if (task.ticket()!=id || !valid()) return;
        if (proposed.kind==Kind::Move && screen::cursor()!=display.cursor)
            return finish(QStringLiteral("光标已被移动，剩余动作未执行"));
        advanceDisplay();
    });
}
