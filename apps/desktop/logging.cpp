#include "core/logging.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStandardPaths>
#include <QStringConverter>
#include "log4qt/consoleappender.h"
#include "log4qt/level.h"
#include "log4qt/logmanager.h"
#include "log4qt/loggerrepository.h"
#include "log4qt/patternlayout.h"
#include "log4qt/rollingfileappender.h"

namespace hug {
namespace {
QString g_logFile;
bool g_ready = false;

constexpr qint64 maxLogSize = 5 * 1024 * 1024;
constexpr int maxLogBackups = 5;

bool ensureWritableDir(const QString &dir) {
    if (dir.isEmpty() || !QDir().mkpath(dir)) return false;
    QFile probe(QDir(dir).filePath(QStringLiteral(".huglink-write-test")));
    if (!probe.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
    probe.close();
    probe.remove();
    return true;
}

QStringList candidateLogDirs() {
    QStringList dirs;
    const auto override = qEnvironmentVariable("HUG_LOG_DIR").trimmed();
    if (!override.isEmpty()) dirs << override;
    dirs << QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("logs"));
    const auto local = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (!local.isEmpty()) dirs << QDir(local).filePath(QStringLiteral("logs"));
    return dirs;
}

Log4Qt::LayoutSharedPtr makeLayout() {
    auto *pattern = new Log4Qt::PatternLayout();
    pattern->setConversionPattern(QStringLiteral("%d{yyyy-MM-dd HH:mm:ss.zzz} [%t] %-5p %c - %m%n"));
    pattern->activateOptions();
    return Log4Qt::LayoutSharedPtr(pattern);
}
}

QString logFilePath() {
    return g_logFile;
}

QString initLogging() {
    if (g_ready) return g_logFile;
    auto *root = Log4Qt::Logger::rootLogger();
    root->removeAllAppenders();
    root->setLevel(Log4Qt::Level::DEBUG_INT);
    const auto layout = makeLayout();

    // File output: prefer <exe>/logs for the portable package, then user data.
    // Each run creates a new timestamped file so previous runs are preserved.
    const auto now=QDateTime::currentDateTime();
    for (const auto &dir : candidateLogDirs()) {
        if (!ensureWritableDir(dir)) continue;
        auto path=QDir(dir).filePath(QStringLiteral("HugLink_%1.log").arg(now.toString(QStringLiteral("yyyyMMdd_HHmmss"))));
        if (QFileInfo::exists(path))
            path=QDir(dir).filePath(QStringLiteral("HugLink_%1.log").arg(now.toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"))));
        auto *file = new Log4Qt::RollingFileAppender(layout, path, false);
        file->setName(QStringLiteral("HugLinkFile"));
        file->setEncoding(QStringConverter::Encoding::Utf8);
        file->setMaximumFileSize(maxLogSize);
        file->setMaxBackupIndex(maxLogBackups);
        file->activateOptions();
        if (QFileInfo::exists(path)) {
            root->addAppender(file);
            g_logFile = path;
            break;
        }
        delete file;
    }

    // Console output is only visible when started from a terminal or IDE.
    auto *console = new Log4Qt::ConsoleAppender(layout, Log4Qt::ConsoleAppender::STDOUT_TARGET);
    console->setName(QStringLiteral("HugLinkConsole"));
    console->activateOptions();
    root->addAppender(console);

    Log4Qt::LogManager::setHandleQtMessages(true);
    g_ready = true;

    if (g_logFile.isEmpty())
        root->warn(QStringLiteral("日志文件不可写，仅输出到控制台"));
    else
        root->info(QStringLiteral("日志文件: %1").arg(QDir::toNativeSeparators(g_logFile)));
    return g_logFile;
}

void shutdownLogging() {
    if (!g_ready) return;
    auto *root = Log4Qt::Logger::rootLogger();
    root->info(QStringLiteral("==== HugLink 日志结束 ===="));
    Log4Qt::LogManager::setHandleQtMessages(false);
    root->removeAllAppenders();
    root->loggerRepository()->shutdown();
    g_ready = false;
    g_logFile.clear();
}
}
