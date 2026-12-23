#include "desktop.h"
#include <QUuid>
#include <QFileInfo>
#include <QDir>
#include "input.h"

namespace hug {
namespace {
QRect client(HWND window) {
    POINT origin{};
    RECT rect{};
    if (!GetClientRect(window, &rect) || !ClientToScreen(window, &origin)) return {};
    return {origin.x, origin.y, rect.right, rect.bottom};
}
QString caption(HWND window) {
    wchar_t buffer[512];
    return QString::fromWCharArray(buffer, GetWindowTextW(window, buffer, 512));
}
HWND focused(HWND window) {
    GUITHREADINFO gui{sizeof(GUITHREADINFO)};
    if (!GetGUIThreadInfo(GetWindowThreadProcessId(window, nullptr), &gui) || gui.hwndActive != window ||
        gui.hwndCapture || gui.flags & (GUI_INMENUMODE | GUI_INMOVESIZE | GUI_POPUPMENUMODE)) return nullptr;
    // Render surfaces sometimes have no child HWND. The active top-level window is
    // still a valid pointer target; keyboard actions additionally check UIA focus.
    return gui.hwndFocus ? gui.hwndFocus : window;
}
LPCWSTR wide(const QString &s) { return reinterpret_cast<LPCWSTR>(s.utf16()); }
}

QList<WindowChoice> WindowChoice::available() {
    QList<WindowChoice> windows;
    EnumWindows([](HWND hwnd, LPARAM arg) -> BOOL {
        DWORD pid{};
        if (!IsWindowVisible(hwnd) || !GetWindowThreadProcessId(hwnd, &pid) || pid == GetCurrentProcessId() ||
            (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) || hwnd == GetShellWindow()) return TRUE;
        auto name = caption(hwnd);
        if (!name.trimmed().isEmpty()) reinterpret_cast<QList<WindowChoice> *>(arg)->append({hwnd, pid, name});
        return TRUE;
    }, reinterpret_cast<LPARAM>(&windows));
    return windows;
}
bool WindowChoice::pin() {
    if (!matches()) return false;
    marker = "HugLink.Scope." + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!SetPropW(handle, wide(marker), handle) || !matches()) { unpin(); return false; }
    return true;
}
void WindowChoice::unpin() {
    if (!marker.isEmpty()) RemovePropW(handle, wide(marker));
    marker.clear();
}
bool WindowChoice::matches() const {
    DWORD pid{};
    return IsWindowVisible(handle) && GetWindowThreadProcessId(handle, &pid) && pid == process && caption(handle) == title &&
        (marker.isEmpty() || GetPropW(handle, wide(marker)) == handle);
}
bool WindowChoice::activate() const {
    if (!matches()) return false;
    if (IsIconic(handle)) ShowWindowAsync(handle, SW_RESTORE);
    return SetForegroundWindow(handle) || GetForegroundWindow() == handle;
}
std::optional<Target> Target::bind(HWND expected) {
    Target t;
    t.window = GetForegroundWindow();
    if (t.window!=expected || !t.window || !GetWindowThreadProcessId(t.window, &t.pid) || t.pid == GetCurrentProcessId()) return {};
    t.area = client(t.window);
    t.title = caption(t.window);
    t.focus = focused(t.window);
    if (!t.focus || t.area.isEmpty() || qint64(t.area.width()) * t.area.height() > 16777216) return {};
    // An HWND can be recycled. A per-session property disappears with the original window.
    t.marker = "HugLink." + QUuid::createUuid().toString(QUuid::WithoutBraces);
    if (!SetPropW(t.window, wide(t.marker), t.window)) return {};
    if (t.current()) return t;
    t.release();
    return {};
}
void Target::release() const {
    RemovePropW(window, wide(marker));
}
bool Target::current(bool checkFocus) const {
    DWORD actual{};
    return window && GetForegroundWindow() == window && IsWindowVisible(window) && !IsIconic(window)
        && GetWindowThreadProcessId(window, &actual) && actual == pid && GetPropW(window, wide(marker)) == window
        && client(window) == area && (!checkFocus || (focused(window) == focus && caption(window) == title));
}

QImage Target::capture() const {
    if (!current()) return {};
    BITMAPINFO info{};
    auto &header = info.bmiHeader;
    header.biSize = sizeof(header);
    header.biWidth = area.width();
    header.biHeight = -area.height();
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    auto dc = CreateCompatibleDC(nullptr);
    if (!dc) return {};
    void *bits{};
    auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    QImage image;
    if (bitmap) {
        auto old = SelectObject(dc, bitmap);
        if (old && PrintWindow(window, dc, PW_CLIENTONLY | PW_RENDERFULLCONTENT)) {
            GdiFlush();
            // Transfer the DIB to the implicitly shared image; no full-resolution CPU copy.
            SelectObject(dc, old);
            old = nullptr;
            image = QImage(static_cast<uchar *>(bits), area.width(), area.height(), QImage::Format_RGB32,
                           [](void *handle) { DeleteObject(static_cast<HBITMAP>(handle)); }, bitmap);
            bitmap = nullptr;
        }
        if (old) SelectObject(dc, old);
        if (bitmap) DeleteObject(bitmap);
    }
    DeleteDC(dc);
    return current() ? image : QImage{};
}

bool Target::uncovered(const Action &action) const {
    if (!action.pointer()) return true;
    const int samples=action.kind==Kind::Drag ? 48 : 0;
    for (int i=0;i<=samples;++i) {
        auto point=area.topLeft()+action.point;
        if (samples) point+=(action.end-action.point)*(double(i)/samples);
        if (GetAncestor(WindowFromPoint({point.x(),point.y()}),GA_ROOT)!=window) return false;
    }
    return true;
}
bool Target::submit(const Action &action) const {
    const QRect desktop(GetSystemMetrics(SM_XVIRTUALSCREEN), GetSystemMetrics(SM_YVIRTUALSCREEN),
                        GetSystemMetrics(SM_CXVIRTUALSCREEN), GetSystemMetrics(SM_CYVIRTUALSCREEN));
    auto events = inputSequence(action, area, desktop);
    inputError.clear();
    occluded=false;
    auto fail = [this](const QString &message) { inputError=message; return false; };
    if (events.empty()) return fail(QStringLiteral("坐标不在客户区或按键无效"));
    if (!uncovered(action)) {
        occluded=true;
        return fail(QStringLiteral("目标位置被其他窗口遮挡，请移开遮挡后重试"));
    }
    for (int key : {VK_RETURN, VK_CONTROL, VK_SHIFT, VK_MENU, VK_LWIN, VK_RWIN, VK_LBUTTON, VK_RBUTTON, VK_MBUTTON})
        if (GetAsyncKeyState(key) & 0x8000) return fail(QStringLiteral("请松开按键和鼠标按钮后重试"));
    if (!current()) return false;
    inputError=submitEvents(events,action.kind);
    return inputError.isEmpty();
}
}
