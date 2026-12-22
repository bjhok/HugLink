// Explicit, interactive hardware check. Never selects a third-party window and never injects input.
#include "platform/windows/automation.h"
#include "platform/windows/selection.h"
#include "platform/windows/apps.h"
#include "platform/windows/frames.h"
#include "core/agent/screenshot.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <cstdio>

using namespace hug;
namespace {
HWND fixture{};
HWND checkbox{};
template<class T> T wait(QFuture<T> result) {
    while (!result.isFinished()) {
        QCoreApplication::processEvents();
        Sleep(5);
    }
    return result.result();
}
}
// The fixture intentionally never takes foreground focus. Use only our own known HWND.
bool Target::current(bool) const {
    DWORD process{};
    return window == fixture && GetWindowThreadProcessId(window, &process) && process == GetCurrentProcessId();
}
QImage Target::capture() const { return {}; } // A GPU test must not pass via GDI.

int main(int argc, char **argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    QCoreApplication app(argc, argv);
    printf("App resolver: Edge=%d Chrome=%d Word/WPS=%d Excel/ET=%d\n",
        !applicationPath(OfficeTool::Edge).isEmpty(),!applicationPath(OfficeTool::Chrome).isEmpty(),
        !applicationPath(OfficeTool::OpenWord).isEmpty(),!applicationPath(OfficeTool::OpenExcel).isEmpty());
    SAFEARRAYBOUND shape[]{{2,1},{3,1}};
    VARIANT data{};
    data.vt = VT_ARRAY | VT_VARIANT;
    data.parray = SafeArrayCreate(VT_VARIANT,2,shape);
    LONG at[]{2,2};
    VARIANT amount{};
    amount.vt = VT_R8;
    amount.dblVal = 123.5;
    if (!data.parray || FAILED(SafeArrayPutElement(data.parray,at,&amount))) return 4;
    const auto rows = excelSelection(data);
    VariantClear(&data);
    printf("Selection fixture=%s\n",qPrintable(rows));
    if (!rows.contains("123.5")) return 5;
    fixture = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"STATIC",
        L"HugLink source test", WS_POPUP | SS_WHITERECT, 100, 100, 256, 128,
        nullptr, nullptr, GetModuleHandle(nullptr), nullptr);
    if (!fixture) return 2;
    checkbox = CreateWindowExW(0, L"BUTTON", L"HugLink UIA test", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
        8, 8, 220, 36, fixture, nullptr, GetModuleHandle(nullptr), nullptr);
    if (!checkbox) return 3;
    ShowWindow(fixture, SW_SHOWNOACTIVATE);
    UpdateWindow(fixture);
    Target t{fixture, checkbox, GetCurrentProcessId(), QRect(100,100,256,128)};
    const QPoint point{24, 26};
    const auto probe = [&] { return wait(QtConcurrent::run([&] { return inspect(t, point); })); };
    auto before = probe();
    const auto tree = wait(QtConcurrent::run([&]{ return readTree(t); }));
    const auto hits = tree.search("HugLink UIA test");
    const bool recognized = !hits.isEmpty() && tree.at(hits.first())->runtime == before.id && tree.at(hits.first())->clickable();
    printf("UIA tree=%d match=%d\n", int(tree.nodes.size()), recognized);
    auto source = std::make_shared<WindowFrames>(true);
    auto grab = [&] { return wait(QtConcurrent::run([&] { return source->capture(t); })); };
    const auto first = grab();
    const auto view=Screenshot::view(1,first.size(),1440,point);
    const auto detail=view.render(first);
    const auto mapped=view.pixelAction({{"action","click"},{"screenshotId","s1"},{"x",48},{"y",52}});
    const bool bound=mapped && mapped->point==point && detail.size()==QSize(512,256) &&
        recognized && tree.at(hits.first())->bounds.contains(mapped->point);
    printf("Screenshot detail=%dx%d mapped to UIA control=%d\n",detail.width(),detail.height(),bound);
    SendMessageW(checkbox, BM_SETCHECK, BST_CHECKED, 0);
    UpdateWindow(checkbox);
    HDC dc = GetDC(fixture);
    RECT marker{40,60,200,100};
    FillRect(dc, &marker, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
    ReleaseDC(fixture, dc);
    const auto after = probe();
    const auto second = grab();
    const bool toggle = verify({Kind::Click, point, {}}, before, after) == Evidence::Toggled;
    const bool frame = first.size() == t.area.size() && second.size() == first.size() &&
        first.pixelColor(100,80).lightness() > 220 && second.pixelColor(100,80).lightness() < 30;
    source->cancel();
    const bool canceled = grab().isNull();
    DestroyWindow(fixture);
    printf("UIA role=%s toggle=%d; WGC %dx%d -> %dx%d pixel change=%d; cancel=%d\n",
        qPrintable(before.role), toggle, first.width(), first.height(), second.width(), second.height(), frame, canceled);
    return recognized && bound && toggle && frame && canceled ? 0 : 1;
}
