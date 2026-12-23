#include "session.h"
#include "core/logging.h"
#include "core/policy/delegation.h"
#include "platform/windows/apps.h"
#include <QFutureWatcher>
#include <QtConcurrent/QtConcurrentRun>
#include <QThread>

using namespace hug;
namespace {
std::optional<QPoint> at(const Action &action) {
    if (action.pointer()) return action.point;
    return {};
}
}

void Session::prepareAction(const Action &action, quint64 id) {
    if (action.pointer() && !target->uncovered(action)) return waitForClearance(id,action);
    const auto warning=progress.loopWarning(action);
    if (!warning.isEmpty()) {
        if (task.repairCount()>=2) return pauseDisplay(warning);
        return replan(warning);
    }
    if (progress.repeatedScroll(action))
        return replan(QStringLiteral("已阻止重复滚动。请检查当前窗口、滚动区域和可见目标。"));
    preview = action.preview();
    if (action.clicks() && lastWindowClick==activeWindow && !lastWindowPatch.pixels.isNull() &&
        (lastWindowPatch.bounds.topLeft()+lastWindowPatch.center-action.point).manhattanLength()<=12 &&
        lastWindowPatch.matchesDisplay(frame.copy(lastWindowPatch.bounds)))
        return replan(QStringLiteral("上次点击处未发生变化，已阻止重复点击"));
    proposed = action;
    if (pointerNeedsFrame()) patch = Patch::around(frame, action.point);
    if (pointerNeedsFrame() && action.kind == Kind::Drag) endPatch = Patch::around(frame, action.end);
    frame = {};
    capturing = true;
    auto watcher = new QFutureWatcher<Control>(this);
    connect(watcher, &QFutureWatcher<Control>::finished, this, [this, watcher, id] {
        capturing = false;
        watcher->deleteLater();
        if (!task.thinking(id) || !valid()) return;
        baseline = watcher->result();
        if (baseline.blocked) return finish(QStringLiteral("目标受保护或不在当前应用，已停止"));
        if (auto warning=progress.checkTarget(proposed,baseline); !warning.isEmpty()) {
            if (task.repairCount()>=2) return pauseDisplay(warning);
            return replan(warning);
        }
        if ((nativeFeatures() && baseline.id.isEmpty() && !proposed.pointer() && proposed.kind!=Kind::Press) ||
            (windowNode && (baseline.id!=windowNode->runtime || baseline.role!=windowNode->role ||
             (!windowNode->name.isEmpty() && windowNode->name.size()<=96 &&
              baseline.label.simplified()!=windowNode->name.simplified()) ||
             (windowNode->option() && windowNode->checked && baseline.checked()!=windowNode->checked))))
            return replan(QStringLiteral("控件已变化或被遮挡，请重新定位"));
        if (proposed.kind==Kind::Type && committed.contains(QString::number(activeWindow)+":"+baseline.id+"|"+preview))
            return replan(QStringLiteral("同一输入框已提交过这些文字，请检查截图，勿重复输入"));
        if (!proposed.pointer() && nativeFeatures() && !observed.sameFocus(baseline))
            return finish(QStringLiteral("等待模型期间焦点或内容已变化，未输入"));
        observed = {};
        if (pointerNeedsFrame()) images->image = patch.marked();
        if (pointerNeedsFrame() && proposed.kind == Kind::Drag) {
            const auto end = endPatch.marked();
            const auto start = images->image;
            QImage both(start.width()+8+end.width(), qMax(start.height(), end.height()), QImage::Format_RGB32);
            both.fill(Qt::black);
            QPainter painter(&both);
            painter.drawImage(0,0,start);
            painter.drawImage(start.width()+8,0,end);
            painter.end();
            images->image = both;
        }
        if (!task.propose(id, proposed)) return;
        if (autoInput) return checkBefore();
        const auto role = baseline.role.isEmpty() ? QStringLiteral("视觉定位") : "UIA · " + baseline.role;
        log("hug.session")->info(QStringLiteral("等待批准: %1 · %2").arg(role, preview.simplified().left(200)));
        show(QStringLiteral("第 %1 轮 · %2\n%3\n请在对话条点击批准或停止").arg(task.round()).arg(role, preview), true);
    });
    watcher->setFuture(QtConcurrent::run([window=*target, point=at(action)] { return inspect(window, point); }));
}

void Session::checkBefore() {
    capturing = true;
    show(QStringLiteral("正在复查控件和点击位置 · 可随时停止"));
    auto watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, id=task.ticket()] {
        capturing = false;
        watcher->deleteLater();
        if (task.ticket() != id || !valid()) return;
        if (proposed.pointer() && !target->uncovered(proposed)) return waitForClearance(id,proposed);
        if (shown.hasExpired(3000) || !watcher->result())
            return replan(QStringLiteral("控件或操作区域已变化，未执行，请重新观察"));
        execute(id);
    });
    watcher->setFuture(QtConcurrent::run([window=*target, source=frames, expected=patch, destination=endPatch, control=baseline,
                                         point=at(proposed), pixels=pointerNeedsFrame()] {
        if (pixels) {
            const auto fresh = source->capture(window);
            if (fresh.size()!=window.area.size() || !expected.matchesDisplay(fresh.copy(expected.bounds)) ||
                (!destination.pixels.isNull() && !destination.matchesDisplay(fresh.copy(destination.bounds)))) return false;
        }
        if (!WindowFrames::nativeAvailable()) return true;
        const auto now=inspect(window,point);
        if (now.blocked) return false;
        // Custom surfaces may have no UIA peer. The pinned HWND, client bounds and
        // hit-testing still apply, as do pixel checks for model-proposed clicks.
        if (control.id.isEmpty()) return now.id.isEmpty();
        return control.sameFocus(now);
    }));
}

void Session::waitForClearance(quint64 id,Action point,int attempts) {
    if (task.ticket()!=id || !valid()) return;
    if (attempts==10) {
        if (!task.repair(id,true)) return pauseDisplay(QStringLiteral("目标被遮挡，请移开遮挡后继续。"));
        id=task.ticket();
        proposed={}; baseline={}; patch={}; endPatch={}; images->image={};
        log("hug.session")->info(QStringLiteral("目标被遮挡，已撤销待执行操作，等待重新观察"));
        show(QStringLiteral("目标被遮挡，正在等待恢复 · 未操作"));
    }
    if (!target->current()) return pauseDisplay(QStringLiteral("窗口已变化，请核对目标后继续。"));
    if (!attempts) return pauseDisplay(QStringLiteral("目标仍被遮挡，未执行。请移开遮挡后点「继续」。"));
    if (!target->uncovered(point)) {
        QTimer::singleShot(200,this,[this,id,point,attempts]{waitForClearance(id,point,attempts-1);});
        return;
    }
    history+=QStringLiteral("遮挡已消失，上一步未执行，请按新图重新规划。\n");
    if (!continuous && scope.size()<2) return show(QStringLiteral("遮挡已消失，批准后重新观察"),true);
    observe();
}

void Session::execute(quint64 id) {
    images->image = {};
    endPatch = {};
    const auto approved=task.consume(id);
    if (!approved || !target->current()) return finish(QStringLiteral("目标已改变，未完成输入，不自动重试"));
    if (!target->submit(*approved)) {
        // Only a pre-injection hit-test failure is recoverable. Never replay partial SendInput.
        if (target->occluded) return waitForClearance(id,*approved);
        return finish(target->inputError.isEmpty() ? QStringLiteral("目标已改变，未完成输入，不自动重试") : target->inputError);
    }
    clickedDocument.clear();
    if (autoInput && proposed.kind==Kind::Click) {
        clickedDocument=tree.documentId();
        navigationUntil=budget.elapsed()+3000;
    }
    log("hug.session")->info(QStringLiteral("提交单窗口动作: %1").arg(preview.simplified().left(200)));
    remember(proposed);
    progress.clicked(proposed,baseline);
    task.inputSubmitted(id);
    if (proposed.kind!=Kind::Move) {
        lastWindowClick=activeWindow;
        lastWindowPatch=proposed.clicks() ? patch : Patch{};
    }
    lookRequests=0;
    windowEffect=proposed;
    if (proposed.kind==Kind::Type) committed << QString::number(activeWindow)+":"+baseline.id+"|"+preview;
    history += QStringLiteral("窗口%1: ").arg(activeWindow+1) + preview + '\n';
    show(QStringLiteral("动作已提交，正在读取控件结果"));
    QTimer::singleShot(200, this, [this, id] {
        if (task.ticket() == id && valid()) checkAfter(id);
    });
}

struct Review { Evidence evidence; Control focus; };
void Session::checkAfter(quint64 id) {
    capturing = true;
    auto watcher = new QFutureWatcher<Review>(this);
    connect(watcher, &QFutureWatcher<Review>::finished, this, [this, watcher, id] {
        capturing = false;
        watcher->deleteLater();
        if (task.ticket() != id || !valid()) return;
        const auto review = watcher->result();
        const auto evidence = review.evidence;
        windowEvidence=evidence;
        const auto report = evidenceText(evidence);
        log("hug.session")->info(QStringLiteral("动作核验结果: %1").arg(report));
        history += QStringLiteral("核验：") + report + '\n';
        baseline = {};
        patch = {};
        proposed = {};
        const bool planning = continuous || scope.size() == 2;
        const bool next = task.review(id, evidence, planning && !review.focus.blocked && !review.focus.id.isEmpty());
        if (!next) {
            if (planning && evidence == Evidence::Unknown && !review.focus.blocked && !review.focus.id.isEmpty()) {
                // Unknown outcome is not success. Ask for fresh evidence, never replay the input.
                if (!task.repair(id,autoInput)) return show(report + QStringLiteral(" · 自动分析次数已用完 · 批准后手动继续"), true);
                history += QStringLiteral("动作已提交，结果未确认。请检查新画面，不要重做，必要时选择其他步骤。\n");
                show(QStringLiteral("结果未确认 · 重新观察并分析原因"));
                QTimer::singleShot(650, this, [this, ticket=task.ticket(), expected=review.focus] {
                    if (task.ticket()==ticket && task.phase()==Task::Reviewing && valid()) nextRound(expected);
                });
                return;
            }
            if (autoInput) {
                if (review.focus.blocked) return finish(QStringLiteral("受保护的窗口焦点，未发送新截图。"));
                history+=QStringLiteral("控件未提供完整核验结果，请按新截图核对，不要重放已提交的操作。\n");
                return nextRound();
            }
            return show(report + QStringLiteral(" · 批准后发送新截图继续"), true);
        }
        show(report + QStringLiteral(" · 即将发图规划下一步"));
        QTimer::singleShot(100, this, [this, id, expected=review.focus] {
            if (task.ticket() == id && task.phase() == Task::Reviewing && valid()) nextRound(expected);
        });
    });
    watcher->setFuture(QtConcurrent::run([window=*target, before=baseline, action=proposed, region=patch, source=frames, autoPlan=continuous || scope.size()==2]() -> Review {
        if (autoPlan && !region.pixels.isNull() && (action.kind == Kind::Scroll || action.kind == Kind::Drag)) {
            const auto fresh = source->capture(window);
            if (!fresh.isNull() && !region.matches(fresh)) return {Evidence::ViewChanged, inspect(window)};
        }
        // Only repeat the observation, never the input.
        for (int attempt = 0; attempt < 3 && window.current(false); ++attempt) {
            auto after = inspect(window, at(action));
            if (!before.same(after)) break;
            auto result = verify(action, before, after);
            if (result != Evidence::Unknown) {
                if (!autoPlan) return {result, {}};
                return {result, action.kind == Kind::Type ? after : inspect(window)};
            }
            if (attempt < 2) QThread::msleep(160);
        }
        return {Evidence::Unknown, autoPlan ? inspect(window) : Control{}};
    }));
}

void Session::nextRound(std::optional<Control> expected) {
    // Rebind child focus/title only within the original, still-marked window.
    auto refreshed = Target::bind(target->window);
    if (!refreshed || !target->current(false) || refreshed->window != target->window) {
        if (refreshed) refreshed->release();
        return finish(QStringLiteral("原窗口已失效"));
    }
    target->release();
    target = refreshed;
    if (scope.at(activeWindow).title!=target->title &&
        (!clickedDocument.isEmpty() || matchesApplication(target->pid,OfficeTool::Browser))) {
        scope[activeWindow].title=target->title;
        if (clickedDocument.isEmpty() || budget.elapsed()>navigationUntil || !scope.at(activeWindow).matches()) {
            releaseSource();
            return pauseDisplay(QStringLiteral("窗口内容已变化，请确认「%1」后继续。").arg(scope.at(activeWindow).title.left(80)));
        }
        requiredDocument=std::exchange(clickedDocument,QString{});
        expected.reset();
    }
    observe(std::move(expected));
}
