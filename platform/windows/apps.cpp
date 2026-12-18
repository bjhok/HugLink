#include "apps.h"
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QSettings>
#include <QDesktopServices>
#include <QStandardPaths>
#include <windows.h>
#include <shellapi.h>
#include <QUrl>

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
bool openDesktopApplication(OfficeTool tool) {
    if (tool == OfficeTool::Browser) return searchWindowsApplication(QStringLiteral("browser"));
    QString name;
    switch (tool) {
    case OfficeTool::Notepad: name=QStringLiteral("Notepad"); break;
    case OfficeTool::Calculator: name=QStringLiteral("Calculator"); break;
    case OfficeTool::Paint: name=QStringLiteral("Paint"); break;
    case OfficeTool::OpenWord: name=QStringLiteral("Word"); break;
    case OfficeTool::OpenExcel: name=QStringLiteral("Excel"); break;
    case OfficeTool::Wps: name=QStringLiteral("WPS Office"); break;
    case OfficeTool::Edge: name=QStringLiteral("Microsoft Edge"); break;
    case OfficeTool::Chrome: name=QStringLiteral("Google Chrome"); break;
    case OfficeTool::Firefox: name=QStringLiteral("Mozilla Firefox"); break;
    case OfficeTool::Code: name=QStringLiteral("Visual Studio Code"); break;
    default: return false;
    }
    return searchWindowsApplication(name);
}
bool searchWindowsApplication(const QString &name) {
    if (name.trimmed().isEmpty() || name.size() > 64) return false;
    struct Match { QString name; HWND window{}; } match{name.trimmed(),nullptr};
    EnumWindows([](HWND window,LPARAM value) -> BOOL {
        auto &search=*reinterpret_cast<Match *>(value);
        if (!IsWindowVisible(window) || window==GetShellWindow()) return TRUE;
        wchar_t title[512]{};
        const auto length=GetWindowTextW(window,title,512);
        if (!length) return TRUE;
        const auto text=QString::fromWCharArray(title,length).trimmed();
        if (text.compare(search.name,Qt::CaseInsensitive)==0 || text.contains(search.name,Qt::CaseInsensitive))
            search.window=window;
        return search.window ? FALSE : TRUE;
    },reinterpret_cast<LPARAM>(&match));
    if (match.window) {
        if (IsIconic(match.window)) ShowWindowAsync(match.window,SW_RESTORE);
        if (SetForegroundWindow(match.window) || GetForegroundWindow()==match.window) return true;
    }
    QList<INPUT> events;
    auto key=[&](WORD vk,bool up=false) { INPUT i{}; i.type=INPUT_KEYBOARD; i.ki.wVk=vk; if(up)i.ki.dwFlags=KEYEVENTF_KEYUP; events.append(i); };
    key(VK_LWIN); key('S'); key('S',true); key(VK_LWIN,true);
    if (SendInput(UINT(events.size()),events.data(),sizeof(INPUT))!=UINT(events.size())) return false;
    Sleep(450);
    events.clear();
    for (QChar ch:name) {
        INPUT i{}; i.type=INPUT_KEYBOARD; i.ki.wScan=ch.unicode(); i.ki.dwFlags=KEYEVENTF_UNICODE; events.append(i);
        i.ki.dwFlags|=KEYEVENTF_KEYUP; events.append(i);
    }
    key(VK_RETURN);
    key(VK_RETURN,true);
    return SendInput(UINT(events.size()),events.data(),sizeof(INPUT))==UINT(events.size());
}
}
