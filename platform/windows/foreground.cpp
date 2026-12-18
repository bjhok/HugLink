#include "foreground.h"
#include "apps.h"
#include <QFileInfo>
namespace hug {
bool matchesApplication(DWORD pid, OfficeTool tool) {
    auto process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if (!process) return false;
    wchar_t path[2048];
    DWORD size=2048;
    const bool ok=QueryFullProcessImageNameW(process,0,path,&size);
    CloseHandle(process);
    if (!ok) return false;
    const auto file=QFileInfo(QString::fromWCharArray(path,size)).fileName().toLower();
    switch (tool) {
    case OfficeTool::OpenWord: return file=="winword.exe" || file=="wps.exe";
    case OfficeTool::OpenExcel: return file=="excel.exe" || file=="et.exe";
    case OfficeTool::Wps: return file=="wps.exe" || file=="et.exe";
    case OfficeTool::Notepad: return file=="notepad.exe";
    case OfficeTool::Chrome: return file=="chrome.exe";
    case OfficeTool::Edge: return file=="msedge.exe";
    case OfficeTool::Firefox: return file=="firefox.exe";
    default: return false;
    }
}

namespace { Foreground *tracker{}; }
Foreground::Foreground() {
    tracker=this;
    remember(GetForegroundWindow());
    hook=SetWinEventHook(EVENT_SYSTEM_FOREGROUND,EVENT_SYSTEM_FOREGROUND,nullptr,changed,0,0,
                         WINEVENT_OUTOFCONTEXT|WINEVENT_SKIPOWNPROCESS);
}
Foreground::~Foreground() {
    if (hook) UnhookWinEvent(hook);
    if (tracker==this) tracker=nullptr;
}
void CALLBACK Foreground::changed(HWINEVENTHOOK,DWORD,HWND hwnd,LONG,LONG,DWORD,DWORD) {
    if (tracker) tracker->remember(hwnd);
}
void Foreground::remember(HWND hwnd) {
    DWORD pid{};
    if (!hwnd || !GetWindowThreadProcessId(hwnd,&pid) || pid==GetCurrentProcessId()) return;
    last=hwnd;
    process=pid;
}
std::optional<WindowChoice> Foreground::previous(bool primary) const {
    if (!last || !IsWindowVisible(last) || IsIconic(last)) return {};
    if (!primary && (last==GetShellWindow() || GetWindowLongPtrW(last,GWL_EXSTYLE)&WS_EX_TOOLWINDOW)) return {};
    wchar_t text[512]{};
    const auto length=GetWindowTextW(last,text,512);
    if (!primary && length<=0) return {};
    WindowChoice choice{last,process,QString::fromWCharArray(text,length)};
    return choice.matches() ? std::optional(choice) : std::nullopt;
}
bool Foreground::unchanged(const WindowChoice &choice) const {
    DWORD actual{};
    auto current=GetForegroundWindow();
    return last==choice.handle && process==choice.process && choice.matches() &&
           (current==choice.handle || (GetWindowThreadProcessId(current,&actual) && actual==GetCurrentProcessId()));
}
}
