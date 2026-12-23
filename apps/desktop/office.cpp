#include "session.h"
#include "core/logging.h"
#include "platform/windows/apps.h"
#include "core/policy/web.h"
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QProcess>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrentRun>

using namespace hug;
namespace {
QString documents() { return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation); }
QString workspace() {
    const auto root = documents();
    return root.isEmpty() ? QString{} : QDir(root).filePath("HugLink");
}
bool launchSystem(const QString &program, const QStringList &args = {}) {
    wchar_t folder[MAX_PATH];
    auto size = GetSystemDirectoryW(folder, MAX_PATH);
    if (!size || size >= MAX_PATH) return false;
    const auto root = QString::fromWCharArray(folder, size);
    return QProcess::startDetached(QDir(root).filePath(program), args, root);
}
bool openResult(OfficeTool tool, const QString &path) {
    switch (tool) {
    case OfficeTool::Text: return launchSystem("notepad.exe", {QDir::toNativeSeparators(path)});
    case OfficeTool::Word:
    case OfficeTool::Excel:
    case OfficeTool::Table: return QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    case OfficeTool::Documents: return !documents().isEmpty() && QDesktopServices::openUrl(QUrl::fromLocalFile(documents()));
    case OfficeTool::Web: {
        auto url = website(path);
        return url && QDesktopServices::openUrl(*url);
    }
    default: return false;
    }
}
}
bool Session::launch(OfficeTool tool,const QString &argument) {
    return launcher ? launcher(tool,argument) : openResult(tool,argument);
}
QStringList Session::resultNames() const {
    QStringList names;
    for (const auto &path : resultPaths) names << QFileInfo(path).fileName();
    return names;
}
void Session::openResults() {
    if (!active() && !resultPaths.isEmpty())
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(resultPaths.first()).absolutePath()));
}
void Session::runPlan(const OfficePlan &steps, quint64 id) {
    if (!valid() || !task.beginRun(id)) return;
    if (steps.isEmpty() || steps.front().tool == OfficeTool::Unsupported)
        return finish(QStringLiteral("模型无法完成此请求，未执行操作。"));
    log("hug.office")->info(QStringLiteral("开始执行计划: %1 步").arg(steps.size()));
    plan = steps;
    resultPaths.clear();
    runStep(id, 0);
}
void Session::runStep(quint64 id, int index) {
    if (!task.running(id) || !valid()) return;
    if (index >= plan.size()) {
        if (resultPaths.isEmpty()) return finish(QStringLiteral("已请求打开 %1 个应用或网页").arg(index));
        auto report = QStringLiteral("已完成 %1 步 · 已保存并回读 %2 个文件").arg(index).arg(resultPaths.size());
        if (unopened) report += QStringLiteral(" · %1 个文件未能自动打开").arg(unopened);
        return finish(report);
    }
    if (budget.elapsed()>=deadline) {
        nextPlanStep=index;
        return pauseForTimeout();
    }
    const auto step = plan.at(index);
    const bool creates = !step.extension().isEmpty();
    log("hug.office")->info(QStringLiteral("步骤 %1/%2: %3").arg(index+1).arg(plan.size())
        .arg(creates ? QStringLiteral("创建 %1「%2」").arg(step.extension(), step.title)
                     : QStringLiteral("打开应用「%1」").arg(step.title)));
    show(QStringLiteral("自动办公 %1 / %2 · %3").arg(index+1).arg(plan.size())
        .arg(creates ? QStringLiteral("创建并核验 %1 文件").arg(step.extension()) : QStringLiteral("启动应用")));
    auto complete = [this, id, index, tool=step.tool, web=step.title, appName=step.title](const QString &path) {
        if (!task.running(id) || !valid()) return;
        if (!path.isEmpty()) {
            log("hug.office")->info(QStringLiteral("文件已生成并回读核验: %1").arg(QDir::toNativeSeparators(path)));
            resultPaths.append(path);
        }
        if (path.isEmpty() && tool!=OfficeTool::Web) {
            // Some planners return a single open step even when the request
            // also contains a follow-up task. Verify it on screen, do not exit.
            if (plan.size()==1 && (prefs.profile().primary || tool==OfficeTool::OpenApplication)) {
                task.plan();
                return launchAndObserve(tool,appName);
            }
            return openApplication(tool,appName,[this,id,index]{ runStep(id,index+1); });
        }
        const auto &argument = tool == OfficeTool::Web ? web : path;
        if ((path.isEmpty() || openCreated) && !launch(tool,argument)) {
            if (path.isEmpty()) {
                if (index == 0) return replan(QStringLiteral("首个应用启动失败；请换用可用的本地文件输出方式，不重复启动"));
                return finish(QStringLiteral("无法启动应用，已保留完成的步骤，不重复执行"));
            }
            // Failure to open an otherwise verified document must not lose subsequent outputs.
            log("hug.office")->warn(QStringLiteral("文件已保存但无法自动打开: %1").arg(QDir::toNativeSeparators(path)));
            ++unopened;
        }
        QTimer::singleShot(0, this, [this, id, index] { runStep(id, index+1); });
    };
    if (!creates) return complete({});
    auto watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, id, complete] {
        watcher->deleteLater();
        if (!task.running(id) || !valid()) return;
        const auto path = watcher->result();
        if (path.isEmpty()) return finish(QStringLiteral("创建或核验失败，请检查“文档”文件夹写入权限"));
        complete(path);
    });
    watcher->setFuture(QtConcurrent::run([step, directory=outputRoot.isEmpty() ? workspace() : outputRoot] { return saveNewDocument(directory, step); }));
}
