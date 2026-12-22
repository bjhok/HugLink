#include "apps.h"
#include <QDir>
#include <QFileInfo>
#include <QLocale>
#include <QSettings>
#include <windows.h>

namespace hug {
namespace {
QString verified(const QString &candidate, const QString &file) {
    const auto path = QDir::fromNativeSeparators(candidate);
    const QFileInfo info(path);
    if (path.startsWith("//") || !info.isAbsolute() || info.fileName().compare(file, Qt::CaseInsensitive) ||
        !info.isFile() || info.isSymLink() || path.compare(info.canonicalFilePath(), Qt::CaseInsensitive)) return {};
    return path;
}
QString locate(const QString &file, const QStringList &folders) {
    for (const auto &variable : {"ProgramW6432", "ProgramFiles", "ProgramFiles(x86)", "LOCALAPPDATA"}) {
        const auto root = qEnvironmentVariable(variable);
        if (root.isEmpty()) continue;
        for (const auto &folder : folders) {
            auto match = verified(QDir(root).filePath(folder + '/' + file), file);
            if (!match.isEmpty()) return match;
        }
    }
    for (const QString hive : {"HKEY_LOCAL_MACHINE", "HKEY_CURRENT_USER"}) {
        QSettings paths(hive + "\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + file, QSettings::NativeFormat);
        const auto path = verified(paths.value(".").toString(), file);
        if (!path.isEmpty()) return path;
    }
    return {};
}
}
QString applicationPath(OfficeTool tool) {
    const QStringList office{"Microsoft Office/root/Office16", "Microsoft Office/Office16", "Microsoft Office/Office15"};
    switch (tool) {
    case OfficeTool::Edge: return locate("msedge.exe", {"Microsoft/Edge/Application"});
    case OfficeTool::Chrome: return locate("chrome.exe", {"Google/Chrome/Application"});
    case OfficeTool::Firefox: return locate("firefox.exe", {"Mozilla Firefox"});
    case OfficeTool::Code: return locate("Code.exe", {"Microsoft VS Code", "Programs/Microsoft VS Code"});
    case OfficeTool::Wps: return locate("wps.exe", {});
    case OfficeTool::OpenWord: {
        auto word = locate("winword.exe", office);
        return word.isEmpty() ? applicationPath(OfficeTool::Wps) : word;
    }
    case OfficeTool::OpenExcel: {
        auto excel = locate("excel.exe", office);
        if (!excel.isEmpty()) return excel;
        const auto wps = applicationPath(OfficeTool::Wps);
        return wps.isEmpty() ? QString{} : verified(QFileInfo(wps).dir().filePath("et.exe"), "et.exe");
    }
    default: return {};
    }
}
// A browser tab or document title mentioning the app is not its process.
bool matchesExecutable(const QString &file, OfficeTool tool, const QString &name) {
    const auto exe=file.toLower();
    switch (tool) {
    case OfficeTool::OpenWord: return exe=="winword.exe";
    case OfficeTool::OpenExcel: return exe=="excel.exe";
    case OfficeTool::Wps: return exe=="wps.exe" || exe=="et.exe" || exe=="wpp.exe";
    case OfficeTool::Notepad: return exe=="notepad.exe";
    case OfficeTool::Calculator: return exe=="calculatorapp.exe" || exe=="calculator.exe" || exe=="calc.exe";
    case OfficeTool::Paint: return exe=="mspaint.exe";
    case OfficeTool::Code: return exe=="code.exe";
    case OfficeTool::Browser: return exe=="chrome.exe" || exe=="msedge.exe" || exe=="firefox.exe" || exe=="brave.exe" || exe=="opera.exe";
    case OfficeTool::Chrome: return exe=="chrome.exe";
    case OfficeTool::Edge: return exe=="msedge.exe";
    case OfficeTool::Firefox: return exe=="firefox.exe";
    case OfficeTool::OpenApplication: {
        const auto label=name.toLower();
        if (label=="微信" || label=="wechat" || label=="weixin") return exe=="wechat.exe" || exe=="weixin.exe";
        if (label=="飞书") return exe=="feishu.exe" || exe=="lark.exe";
        if (label=="钉钉") return exe=="dingtalk.exe";
        if (label=="企业微信") return exe=="wxwork.exe";
        return !label.isEmpty() && (exe==label+".exe" || exe==label.simplified().remove(' ')+".exe");
    }
    default: return false;
    }
}
QString searchQuery(OfficeTool tool,const QString &name) {
    const bool zh=QLocale::system().language()==QLocale::Chinese;
    switch (tool) {
    case OfficeTool::Notepad: return zh ? QStringLiteral("记事本") : QStringLiteral("Notepad");
    case OfficeTool::Calculator: return zh ? QStringLiteral("计算器") : QStringLiteral("Calculator");
    case OfficeTool::Paint: return zh ? QStringLiteral("画图") : QStringLiteral("Paint");
    case OfficeTool::OpenWord: return "Word";
    case OfficeTool::OpenExcel: return "Excel";
    case OfficeTool::Wps: return "WPS Office";
    case OfficeTool::Browser:
    case OfficeTool::Edge: return "Microsoft Edge";
    case OfficeTool::Chrome: return "Google Chrome";
    case OfficeTool::Firefox: return "Mozilla Firefox";
    case OfficeTool::Code: return "Visual Studio Code";
    case OfficeTool::OpenApplication: return name;
    default: return {};
    }
}
}
