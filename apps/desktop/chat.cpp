#include "session.h"
#include "platform/windows/apps.h"
#include "platform/windows/credentials.h"
#include <QJsonDocument>
#include <QProcess>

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
    if (!installInputGuard()) return show(QStringLiteral("无法启用人工接管监测"));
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
        finish(answer);
        return true;
    }
    if (!office() || !prefs.profile().desktop) return false;
    if (command=="observe" && obj.size()==1) { desktopTurn(); return true; }
    if (obj.size()!=2) return false;
    // Check the tool argument against the current request, not a command grammar or history.
    const auto tool=authorizedApp(obj.value("app").toString(),goal);
    if (!tool || *tool==OfficeTool::OpenApplication) return false;
    if (command=="launch") { launchAndContinue(*tool); return true; }
    if (command=="observe" && !prefs.profile().primary) { desktopTurn(*tool); return true; }
    return false;
}
void Session::launchAndContinue(OfficeTool tool) {
    bool ok=false;
    if (launcher) ok=launcher(tool,{});
    else {
        for (const auto &window:WindowChoice::available()) {
            if (matchesApplication(window.process,tool)) {
                ok=window.activate();
                if (ok) break;
            }
        }
        if (!ok) ok=tool==OfficeTool::Notepad ? searchWindowsApplication(QStringLiteral("Notepad")) : openDesktopApplication(tool);
    }
    if (!ok) return replan(QStringLiteral("应用未启动。请改用 observe 和可见界面操作，或说明原因。"));
    history+=QStringLiteral("已请求启动应用，请根据真实画面核对后继续。\n");
    show(QStringLiteral("正在等待应用窗口…"));
    waitForLaunch(tool,24);
}
void Session::waitForLaunch(OfficeTool tool,int attempts) {
    QTimer::singleShot(300,this,[this,tool,attempts,id=task.ticket()] {
        if (task.ticket()!=id || !valid()) return;
        auto candidate=foreground.previous();
        if (candidate && GetForegroundWindow()==candidate->handle && matchesApplication(candidate->process,tool)) {
            previous=candidate;
            return desktopTurn();
        }
        if (attempts>1) return waitForLaunch(tool,attempts-1);
        finish(QStringLiteral("未确认目标应用已在前台，未发送截图"));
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
