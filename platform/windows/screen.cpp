// Windows desktop driver adapted from Opensky app/native.js and input-guard.js.
// See third_party/opensky/LICENSE. All coordinates below are physical primary-display pixels.
#include "screen.h"
#include "input.h"

namespace hug::screen {
QSize size() { return {GetSystemMetrics(SM_CXSCREEN),GetSystemMetrics(SM_CYSCREEN)}; }
std::optional<QPoint> cursor() {
    POINT pt{};
    if (!GetCursorPos(&pt)) return {};
    return QPoint(pt.x,pt.y);
}
bool held() {
    for (int vk:{VK_LBUTTON,VK_RBUTTON,VK_MBUTTON,VK_XBUTTON1,VK_XBUTTON2,VK_RETURN,VK_SHIFT,VK_CONTROL,VK_MENU,VK_LWIN,VK_RWIN})
        if (GetAsyncKeyState(vk)&0x8000) return true;
    return false;
}
namespace {
Identity identity(HWND root,HWND child) {
    DWORD pid{};
    if (!root || !GetWindowThreadProcessId(root,&pid) || pid==GetCurrentProcessId() || !IsWindowVisible(root)) return {};
    return {root,child,pid};
}
}
Identity focus() {
    const auto active=GetForegroundWindow();
    GUITHREADINFO info{sizeof(info)};
    if (!active || !GetGUIThreadInfo(GetWindowThreadProcessId(active,nullptr),&info) || info.hwndActive!=active ||
        info.hwndCapture || info.flags & GUI_INMOVESIZE) return {};
    return identity(active,info.hwndFocus);
}
Identity hit(QPoint pt) {
    const auto child=WindowFromPoint({pt.x(),pt.y()});
    return identity(GetAncestor(child,GA_ROOT),child);
}
bool canScroll(Identity origin,Identity destination) {
    if (!origin || !destination || origin!=focus()) return false;
    DWORD routing{};
    if (!SystemParametersInfoW(SPI_GETMOUSEWHEELROUTING,0,&routing,0)) return false;
    if (routing==MOUSEWHEEL_ROUTING_MOUSE_POS) return true;
    if (routing!=MOUSEWHEEL_ROUTING_FOCUS && routing!=MOUSEWHEEL_ROUTING_HYBRID) return false;
    return origin.window==destination.window && origin.pid==destination.pid && origin.child &&
           GetAncestor(origin.child,GA_ROOT)==origin.window;
}
Control inspectPoint(Identity expected,QPoint point) {
    if (!expected || hit(point)!=expected) return Control::unavailable(QStringLiteral("指针命中的窗口或焦点已变化"));
    return inspectScreenPoint(expected.window,expected.pid,point);
}
Control inspectFocus(Identity expected) {
    if (!expected || focus()!=expected) return Control::unavailable(QStringLiteral("前台窗口或键盘焦点已变化"));
    // Password masking is checked even for a classic EDIT which does not expose a UIA peer.
    wchar_t cls[64]{};
    if (expected.child && GetClassNameW(expected.child,cls,64) &&
        (QString::fromWCharArray(cls).endsWith("edit",Qt::CaseInsensitive) ||
         QString::fromWCharArray(cls).startsWith("RichEdit",Qt::CaseInsensitive)) &&
        GetWindowLongPtrW(expected.child,GWL_STYLE)&ES_PASSWORD) { Control c; c.blocked=true; return c; }
    return inspectKeyboardFocus(expected.window,expected.pid);
}
QImage capture(QRect area) {
    if (area.isEmpty() || !QRect(QPoint{},size()).contains(area) || qint64(area.width())*area.height()>33554432) return {};
    const auto dc=GetDC(nullptr);
    if (!dc) return {};
    const auto dst=CreateCompatibleDC(dc);
    BITMAPINFO info{};
    auto &h=info.bmiHeader;
    h.biSize=sizeof(h); h.biWidth=area.width(); h.biHeight=-area.height();
    h.biPlanes=1; h.biBitCount=32; h.biCompression=BI_RGB;
    void *data{};
    auto bmp=dst ? CreateDIBSection(dc,&info,DIB_RGB_COLORS,&data,nullptr,0) : nullptr;
    QImage result;
    if (bmp) {
        const auto old=SelectObject(dst,bmp);
        // Read the composed desktop without forcing a layered-window repaint
        // on every live sample and every hover check.
        bool ok=old && old!=HGDI_ERROR && BitBlt(dst,0,0,area.width(),area.height(),dc,area.x(),area.y(),SRCCOPY);
        if (!ok && old && old!=HGDI_ERROR)
            ok=BitBlt(dst,0,0,area.width(),area.height(),dc,area.x(),area.y(),SRCCOPY|CAPTUREBLT);
        if (ok) GdiFlush();
        if (old && old!=HGDI_ERROR) SelectObject(dst,old);
        if (ok) result=QImage(static_cast<uchar*>(data),area.width(),area.height(),QImage::Format_RGB32,
                              [](void *ptr){ DeleteObject(static_cast<HBITMAP>(ptr)); },bmp);
        else DeleteObject(bmp);
    }
    if (dst) DeleteDC(dst);
    ReleaseDC(nullptr,dc);
    return result;
}
bool move(QPoint p) {
    return QRect(QPoint{},size()).contains(p) && SetCursorPos(p.x(),p.y()) && cursor()==p;
}
QString inject(const Action &a,Identity expected) {
    const QRect desktop(GetSystemMetrics(SM_XVIRTUALSCREEN),GetSystemMetrics(SM_YVIRTUALSCREEN),
                        GetSystemMetrics(SM_CXVIRTUALSCREEN),GetSystemMetrics(SM_CYVIRTUALSCREEN));
    auto events=inputSequence(a,QRect(QPoint{},size()),desktop);
    if (!expected || events.empty()) return QStringLiteral("目标已失效或输入无效");
    if (a.pointer()) {
        if (a.kind==Kind::Move || cursor()!=a.point || hit(a.point)!=expected)
            return QStringLiteral("光标或命中窗口已变化，未点击");
        // SetCursorPos was checked separately. Do not move a second time in SendInput.
        events.erase(events.begin());
    } else if (focus()!=expected) return QStringLiteral("键盘焦点变化，已停止");
    return submitEvents(events,a.kind);
}
}
