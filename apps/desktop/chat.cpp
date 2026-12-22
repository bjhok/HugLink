#include "session.h"
#include "platform/windows/apps.h"
#include "platform/windows/credentials.h"
#include <QJsonDocument>
#include <QSet>

using namespace hug;

void Session::clearChat() {
    if (active()) return;
    conversation={};
    dismiss();
}
void Session::dismiss() {
    if (active()) return;
    resultPaths.clear();
    show({});
}
void Session::rememberTurn(const QString &answer) {
    if (goal.isEmpty()) return;
    conversation.append(QJsonObject{{"user",goal.left(1200)},{"assistant",answer.left(1600)}});
    while (conversation.size()>4) conversation.removeFirst();
}

// There is a single entry to the agent. No parsing of utterances into executable actions.
void Session::ask(const QString &text) {
    if (active() || text.trimmed().isEmpty()) return;
    if (text.size()>2000) return show(QStringLiteral("一次最多 2000 字"));
    if (capturing) return show(QStringLiteral("上次截图正在释放，请稍后重试"));
    const auto &settings=prefs.profile();
    provider=settings.provider;
    if (!provider.valid() || (deepSeek() && credential(provider.endpoint).isEmpty())) {
        show(QStringLiteral("请先在连接设置中配置模型和密钥"));
        emit setupNeeded();
        return;
    }
    if (settings.desktop && !installInputGuard()) return show(QStringLiteral("无法启用人工接管监测"));
    previous=settings.desktop ? foreground.previous(settings.primary) : std::nullopt;
    officeMode=true;
    goal=text;
    openCreated=settings.openFiles;
    unopened=0;
    resultPaths.clear();
    if (!conversation.isEmpty()) history=QStringLiteral("对话历史（仅供参考）：")+
        QString::fromUtf8(QJsonDocument(conversation).toJson(QJsonDocument::Compact))+'\n';
    budget.start();
    guard.start();
    task.plan();
    emit accepted();
    show(QStringLiteral("正在请求模型 · 可随时点停止"));
    if (settings.desktop && settings.primary && settings.firstFrame) return startDisplay();
    planTurn(task.ticket());
}
void Session::planTurn(quint64 id) {
    const auto &profile=prefs.profile();
    send(provider.planRequest(goal,history,profile.desktop,profile.primary),id);
}
bool Session::handleConversation(const QByteArray &content) {
    const auto obj=QJsonDocument::fromJson(content).object();
    const auto command=obj.value("action").toString();
    if (command=="answer" && obj.size()==2) {
        const auto answer=obj.value("text").toString().trimmed();
        if (answer.isEmpty() || answer.size()>8000) return false;
        if (office()) finish(answer);
        else finishObservation(answer);
        return true;
    }
    if (!office() || !prefs.profile().desktop) return false;
    if (command=="observe" && obj.size()==1) { desktopTurn(); return true; }
    if (obj.size()!=2) return false;
    // Check the tool argument against the current request, not a command grammar or history.
    const auto app=authorizedApp(obj.value("app").toString(),goal);
    if (!app) return false;
    if (command=="launch") {
        launchAndObserve(app->tool,app->name);
        return true;
    }
    if (command=="observe" && !prefs.profile().primary && app->tool!=OfficeTool::OpenApplication) { desktopTurn(app->tool); return true; }
    return false;
}

void Session::launchAndObserve(OfficeTool tool,const QString &name) {
    openApplication(tool,name,[this,name]{
        // A splash screen can disappear between activation and capture. In
        // primary mode never reactivate the old foreground or bind to a splash.
        if (prefs.profile().primary) {
            previous.reset();
            display.openedApp=name;
        } else previous=foreground.current();
        history+=QStringLiteral("已请求打开 %1，请核对实际窗口后继续，不要重复启动。\n").arg(name);
        desktopTurn();
    });
}

// All three protocols (plan, native tools and JSON actions) use the same
// running-window-first policy. A denied activation must not launch a duplicate.
void Session::openApplication(OfficeTool tool,const QString &name,Opened done) {
    if (!valid()) return;
    const auto argument=tool==OfficeTool::OpenApplication ? name : QString{};
    if (launcher || tool==OfficeTool::Documents) {
        if (!launch(tool,argument)) return finish(QStringLiteral("无法打开目标应用或文件夹"));
        return done();
    }
    QSet<DWORD> checked;
    for (const auto &window:WindowChoice::available()) {
        if (checked.contains(window.process)) continue;
        checked.insert(window.process);
        if (!matchesApplication(window.process,tool,argument)) continue;
        if (!window.activate()) show(QStringLiteral("已找到运行中的应用，请点击该窗口继续"));
        else show(QStringLiteral("正在切换到已运行的应用…"));
        return waitForLaunch(tool,argument,40,done);
    }
    const auto query=searchQuery(tool,argument);
    if (query.isEmpty() || screen::held() || !beginWindowsSearch())
        return finish(QStringLiteral("未能打开 Windows 搜索，请松开按键后重试"));
    syncInput();
    show(QStringLiteral("正在通过 Windows 搜索打开 %1…").arg(query));
    waitForSearch(query,30,[this,tool,argument,done]{ waitForLaunch(tool,argument,80,done); });
}
void Session::waitForSearch(const QString &query,int attempts,Opened submitted) {
    QTimer::singleShot(100,this,[this,query,attempts,submitted,id=task.ticket()]{
        if (task.ticket()!=id || !valid()) return;
        auto search=searchForeground();
        if (!search && attempts>1) return waitForSearch(query,attempts-1,submitted);
        if (!search || screen::held() || !typeSearchQuery(search,query))
            return finish(QStringLiteral("未确认 Windows 搜索窗口，已停止"));
        syncInput();
        QTimer::singleShot(650,this,[this,id,search,submitted]{
            if (task.ticket()!=id || !valid()) return;
            if (screen::held() || !submitSearch(search))
                return finish(QStringLiteral("Windows 搜索焦点已变化，未确认打开"));
            syncInput();
            submitted();
        });
    });
}
void Session::waitForLaunch(OfficeTool tool,const QString &name,int attempts,Opened done) {
    // A process name is evidence, not a prerequisite for a full-screen turn.
    // A window-only session still needs a verified target before sharing pixels.
    const bool primary=prefs.profile().primary && (task.phase()!=Task::Running || plan.size()==1);
    QTimer::singleShot(primary ? 600 : 150,this,[this,tool,name,attempts,done,primary,id=task.ticket()] {
        if (task.ticket()!=id || !valid()) return;
        auto candidate=foreground.current();
        const bool matched=candidate && matchesApplication(candidate->process,tool,name);
        if (primary) {
            display.locating=!matched;
            return done();
        }
        if (matched) return done();
        if (attempts>1) return waitForLaunch(tool,name,attempts-1,done);
        finish(QStringLiteral("未确认目标应用已在前台，未继续操作，请检查窗口"));
    });
}
void Session::desktopTurn(std::optional<OfficeTool> additional) {
    const auto &settings=prefs.profile();
    if (settings.primary) return startDisplay();
    if (!previous || !foreground.unchanged(*previous))
        return finish(QStringLiteral("请先点一下要操作的应用，再回到对话条提问。未发送截图。"));
    officeMode=false;
    selectionAllowed=settings.selection && nativeFeatures();
    continuous=nativeFeatures();
    autoInput=settings.automatic && nativeFeatures();
    exportFiles=true;
    gpu=settings.gpu && nativeFeatures();
    scope << *previous;
    if (additional && !matchesApplication(previous->process,*additional)) {
        QList<WindowChoice> matches;
        for (const auto &w:WindowChoice::available())
            if (w.handle!=previous->handle && matchesApplication(w.process,*additional)) matches.append(w);
        if (matches.size()!=1) return finish(QStringLiteral("目标应用窗口不唯一或未打开，未发图"));
        scope << matches.first();
    }
    for (auto &choice:scope)
        if (!choice.pin()) return finish(QStringLiteral("无法锁定目标窗口，未发送截图"));
    task.start();
    switchTo(0);
}
