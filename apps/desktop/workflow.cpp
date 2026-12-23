#include "session.h"
#include "core/logging.h"
#include <QJsonDocument>
#include <QJsonObject>
#include <QtConcurrent/QtConcurrentRun>
using namespace hug;

void Session::releaseSource() {
    if (frames) {
        frames->cancel();
        (void)QtConcurrent::run([source=std::move(frames)]() mutable { source.reset(); });
    }
    if (target) target->release();
    target.reset();
    frame = {};
    tree = {};
}

void Session::switchTo(int index) {
    clickedDocument.clear();
    requiredDocument.clear();
    if (index < 0 || index >= scope.size() || !scope[index].matches())
        return finish(QStringLiteral("目标窗口已关闭或更换，已停止"));
    if (target) {
        if (!target->current()) return finish(QStringLiteral("原窗口已失效"));
        scope[activeWindow].title = target->title;
    }
    releaseSource();
    progress.resetView();
    activeWindow = index;
    query.clear();
    log("hug.session")->info(QStringLiteral("切换目标窗口 [%1/%2]: %3")
        .arg(index+1).arg(scope.size()).arg(scope[index].title.left(80)));
    show(QStringLiteral("正在切回 %1").arg(scope[index].title.left(48)));
    // Windows can delay or decline activation. Wait for the actual foreground identity,
    // never send to whichever window happens to be active when the timer fires.
    const bool requested=scope[index].activate();
    if (!requested) show(QStringLiteral("请点一下目标窗口「%1」继续").arg(scope[index].title.left(48)));
    awaitTarget(task.ticket(),100);
}

void Session::awaitTarget(quint64 id,int attempts) {
    if (task.ticket()!=id || task.phase()!=Task::Selecting || !valid()) return;
    const auto &choice=scope.at(activeWindow);
    if (!choice.matches()) return finish(QStringLiteral("目标窗口已更换，未提交输入"));
    if (!attempts) return finish(QStringLiteral("未能切回目标窗口，未提交输入"));
    if (attempts==90) show(QStringLiteral("请松开按键并点一下「%1」").arg(choice.title.left(48)));
    if (attempts<100 && !((GetAsyncKeyState(VK_RETURN)|GetAsyncKeyState(VK_LBUTTON)|GetAsyncKeyState(VK_RBUTTON)|
                          GetAsyncKeyState(VK_SHIFT)|GetAsyncKeyState(VK_CONTROL)|GetAsyncKeyState(VK_MENU)) & 0x8000)) {
        auto candidate=Target::bind(choice.handle);
        if (candidate && candidate->window==choice.handle && choice.matches()) {
            log("hug.session")->info(QStringLiteral("已锁定目标窗口: %1").arg(choice.title.left(80)));
            target=std::move(candidate);
            task.selected();
            frames=std::make_shared<WindowFrames>(gpu);
            return observe();
        }
        if (candidate) candidate->release();
    }
    QTimer::singleShot(60,this,[this,id,attempts]{ awaitTarget(id,attempts-1); });
}

void Session::remember(const Action &action) {
    if ((action.kind == Kind::Switch || action.kind == Kind::Scroll) && !action.text.isEmpty()) {
        const QJsonObject record{{"window",activeWindow+1},{"untrusted_note",action.text}};
        history += QString::fromUtf8(QJsonDocument(record).toJson(QJsonDocument::Compact)) + '\n';
    }
}

void Session::route(Action action, quint64 id) {
    if (!task.thinking(id) || !valid()) return;
    log("hug.session")->info(QStringLiteral("模型动作: %1").arg(action.preview().simplified().left(200)));
    windowNode.reset();
    if (action.kind == Kind::Switch) {
        if (action.amount > scope.size() || action.amount == activeWindow+1)
            return replan(QStringLiteral("所选窗口不在授权列表内或已在前台"));
        if (!task.redirect(id)) return;
        remember(action);
        history += action.preview() + '\n';
        return switchTo(action.amount-1);
    }
    if (action.kind == Kind::Find) {
        if (query == action.text) return replan(QStringLiteral("没有更多匹配项，请用截图定位或换关键词"));
        query = action.text;
        history += action.preview() + '\n';
        if (!task.redirect(id)) return;
        task.selected();
        if (!continuous && scope.size()<2)
            return show(QStringLiteral("批准后发送新截图与控件检索结果"), true);
        return observe();
    }
    if (action.kind == Kind::Node) {
        const auto *node = tree.at(action.amount);
        if (!node || !node->clickable()) return replan(QStringLiteral("目标控件不可见或不可用，请重新查找"));
        windowNode=*node;
        action = {Kind::Click, node->bounds.center()};
        action.targetLabel=node->name.left(64);
    }
    query.clear();
    prepareAction(action, id);
}

void Session::replan(const QString &reason) {
    if (!valid()) return;
    progress.lastFailure=reason;
    log("hug.session")->warn(QStringLiteral("重新规划: %1").arg(reason.simplified().left(300)));
    const bool recover=autoInput && !office();
    if (!task.repair(task.ticket(),recover))
        return finish(QStringLiteral("已停止：") + reason);
    if (recover && task.recoveryExhausted())
        return pauseDisplay(QStringLiteral("连续 %1 次重新规划仍未提交有效操作，已暂停。请核对目标后继续。\n").arg(task.repairCount())+reason);
    history += QStringLiteral("失败：") + reason + '\n';
    images->image = {};
    patch = {};
    endPatch = {};
    baseline = {};
    proposed = {};
    if (!office() && !continuous && scope.size()<2)
        return show(reason + QStringLiteral(" · 批准后发图重新规划"), true);
    show((recover ? QStringLiteral("第 %1 次重新规划 · %2") : QStringLiteral("第 %1/2 次重新规划 · %2")).arg(task.repairCount()).arg(reason));
    QTimer::singleShot(recover ? task.recoveryDelayMs() : 450, this, [this, id=task.ticket()] {
        if (task.ticket() != id || !valid()) return;
        if (office()) return planTurn(id);
        if (!target || !target->current()) return finish(QStringLiteral("目标已改变，不再规划"));
        observe();
    });
}
