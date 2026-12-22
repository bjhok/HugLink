#pragma once
#include <QString>
#include "log4qt/logger.h"

namespace hug {

// 按类别获取 Log4Qt 日志器，例如 "hug.session" / "hug.screen" / "hug.office" /
// "hug.agent" / "hug.prefs" / "hug.app"。未调用 initLogging() 时（例如单元测试）
// 日志器没有 Appender，消息会被直接丢弃。
inline Log4Qt::Logger *log(const char *category) {
    return Log4Qt::Logger::logger(category);
}

// 初始化日志：每次运行在 <exe>/logs/ 下新建按时间命名的文件
// HugLink_yyyyMMdd_HHmmss.log（UTF-8，按 5 MB 滚动保留 5 份），
// 无法写入程序目录时回退到用户本地数据目录；同时接管 Qt 自身消息。
// 返回当前日志文件路径，没有文件输出时返回空字符串。
QString initLogging();
void shutdownLogging();
QString logFilePath();

}
