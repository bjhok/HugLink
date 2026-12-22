#include "foreground.h"
#include "apps.h"
#include <QFileInfo>
#include <winver.h>
namespace hug {
namespace {
QString processPath(DWORD pid) {
    auto process=OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION,FALSE,pid);
    if (!process) return {};
    wchar_t path[2048];
    DWORD size=2048;
    const bool ok=QueryFullProcessImageNameW(process,0,path,&size);
    CloseHandle(process);
    return ok ? QString::fromWCharArray(path,size) : QString{};
}
// Match localized product resources, never an arbitrary document/window title.
bool productMatches(const QString &path,const QString &name) {
    if (name.isEmpty() || path.size()<3 || path.at(1)!=':') return false;
    const auto file=reinterpret_cast<LPCWSTR>(path.utf16());
    DWORD unused{};
    const auto bytes=GetFileVersionInfoSizeW(file,&unused);
    if (!bytes || bytes>4*1024*1024) return false;
    QByteArray data(bytes,Qt::Uninitialized);
    if (!GetFileVersionInfoW(file,0,bytes,data.data())) return false;
    struct Translation { WORD language,codepage; };
    void *table{};
    UINT size{};
    if (!VerQueryValueW(data.data(),L"\\VarFileInfo\\Translation",&table,&size)) return false;
    const auto entries=static_cast<const Translation *>(table);
    const auto key=[](const QString &s){ return s.normalized(QString::NormalizationForm_KC).toCaseFolded().remove(' '); };
    const auto wanted=key(name);
    for (UINT i=0;i<size/sizeof(Translation);++i) {
        for (auto field:{L"ProductName",L"FileDescription"}) {
            wchar_t query[96]{};
            swprintf(query,96,L"\\StringFileInfo\\%04x%04x\\%ls",entries[i].language,entries[i].codepage,field);
            void *value{};
            UINT length{};
            if (!VerQueryValueW(data.data(),query,&value,&length) || !length) continue;
            auto text=QString::fromWCharArray(static_cast<const wchar_t *>(value),length);
            if (text.endsWith(QChar::Null)) text.chop(1);
            if (key(text)==wanted) return true;
        }
    }
    return false;
}
bool sendKeys(std::initializer_list<WORD> keys) {
    QList<INPUT> events;
    auto key=[&](WORD vk,bool up) {
        INPUT i{}; i.type=INPUT_KEYBOARD; i.ki.wVk=vk;
        if (up) i.ki.dwFlags=KEYEVENTF_KEYUP;
        events.append(i);
    };
    for (auto vk:keys) key(vk,false);
    for (auto it=keys.end();it!=keys.begin();) key(*--it,true);
    return SendInput(UINT(events.size()),events.data(),sizeof(INPUT))==UINT(events.size());
}
}
HWND searchForeground() {
    const auto window=GetForegroundWindow();
    DWORD pid{};
    if (!window || !GetWindowThreadProcessId(window,&pid)) return nullptr;
    const auto file=QFileInfo(processPath(pid)).fileName().toLower();
    return file=="searchhost.exe" || file=="searchapp.exe" || file=="searchui.exe" ? window : nullptr;
}
bool beginWindowsSearch() {
    return sendKeys({VK_LWIN,'S'});
}
bool typeSearchQuery(HWND search,const QString &name) {
    if (!search || name.trimmed().isEmpty() || name.size()>64) return false;
    QList<INPUT> events;
    for (QChar ch:name) {
        INPUT i{}; i.type=INPUT_KEYBOARD; i.ki.wScan=ch.unicode(); i.ki.dwFlags=KEYEVENTF_UNICODE; events.append(i);
        i.ki.dwFlags|=KEYEVENTF_KEYUP; events.append(i);
    }
    return searchForeground()==search && SendInput(UINT(events.size()),events.data(),sizeof(INPUT))==UINT(events.size());
}
bool submitSearch(HWND search) {
    return search && searchForeground()==search && sendKeys({VK_RETURN});
}
bool matchesApplication(DWORD pid,OfficeTool tool,const QString &name) {
    const auto path=processPath(pid);
    return matchesExecutable(QFileInfo(path).fileName(),tool,name) ||
           (tool==OfficeTool::OpenApplication && productMatches(path,name));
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
std::optional<WindowChoice> Foreground::current() const {
    const auto window=previous();
    return window && GetForegroundWindow()==window->handle ? window : std::nullopt;
}
bool Foreground::unchanged(const WindowChoice &choice) const {
    DWORD actual{};
    auto current=GetForegroundWindow();
    return last==choice.handle && process==choice.process && choice.matches() &&
           (current==choice.handle || (GetWindowThreadProcessId(current,&actual) && actual==GetCurrentProcessId()));
}
}
