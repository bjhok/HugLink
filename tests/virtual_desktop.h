#pragma once
// Test-only link replacements; compile in one translation unit per test binary.
#include "apps/desktop/session.h"
#include <atomic>
namespace hug {
static HWND first = reinterpret_cast<HWND>(1), second = reinterpret_cast<HWND>(2);
static std::atomic<HWND> selected{};
static std::atomic<int> scrolls{};
static int grants{};
static QString written;
static bool writable=false;
static int presses=0, delayed=0;
static QList<Action> pointerActions;
static std::atomic<int> captures{};
bool matchesApplication(DWORD pid,OfficeTool tool) { return pid==2 && tool==OfficeTool::OpenExcel; }
Foreground::Foreground() = default;
Foreground::~Foreground() = default;
std::optional<WindowChoice> Foreground::previous(bool) const { return WindowChoice::available().first(); }
bool Foreground::unchanged(const WindowChoice &) const { return true; }

QList<WindowChoice> WindowChoice::available() { return {{first,1,"Browser"},{second,2,"Workbook"}}; }
bool WindowChoice::pin() { ++grants; marker = "test"; return true; }
void WindowChoice::unpin() { --grants; marker.clear(); }
bool WindowChoice::matches() const { return marker == "test"; }
bool WindowChoice::activate() const { selected = handle; return matches(); }
std::optional<Target> Target::bind(HWND expected) {
    if (selected.load()!=expected || (delayed>0 && delayed--)) return {};
    const auto handle = selected.load();
    return Target{handle,handle,1,{0,0,320,200},handle==first?"Browser":"Workbook"};
}
void Target::release() const {}
bool Target::current(bool) const { return selected.load() == window; }
QImage Target::capture() const {
    ++captures;
    QImage image(area.size(), QImage::Format_RGB32);
    image.fill(scrolls ? Qt::black : Qt::white);
    return image;
}
bool Target::submit(const Action &a) const {
    if (window==first && a.pointer()) { pointerActions.append(a); return true; }
    if (window==first && writable && a.kind==Kind::Type) { written+=a.text; return true; }
    if (window==first && a.kind==Kind::Press && a.text=="ctrl+f") { ++presses; return true; }
    if (window != second || a.kind != Kind::Scroll || a.amount != 2) return false;
    ++scrolls;
    return true;
}
Control inspect(const Target &, std::optional<QPoint>) {
    if (writable) return {"field", "edit", false, true, written};
    Control c{"doc", "document", false, true};
    c.label="Budget";
    return c;
}
Tree readTree(const Target &) {
    return {{{0,"doc","document","Budget","sheet","",{0,0,320,200},true,true}}};
}
}

// Replace the entire primary driver, including screen capture. No real input in CTest.
namespace hug::screen {
static QPoint mouse{40,40};
static Identity active{first,first,1};
static QList<Action> events;
static bool secret=false;
static QString value;
static bool clickable=true;
static bool sample=false;
static QRect field{625,335,500,110};
static int fullShots{};
static int afterWrite{};
Control inspectPoint(Identity,QPoint p) {
    if (sample && !field.contains(p)) return {"background","pane"};
    return {"editor",clickable ? "edit" : "button",false,false,QString{}}; }
static bool changeAfterCharacter=false;
static std::atomic<int> shots{};
QSize size() { return {1200,800}; }
std::optional<QPoint> cursor() { return mouse; }
bool held() { return false; }
Identity focus() { return active; }
Identity hit(QPoint pt) { return pt.x()>600 ? Identity{second,second,2}:Identity{first,first,1}; }
Control inspectFocus(Identity target) {
    if (sample && target.window!=second) return {"background","pane",false,true};
    return {"editor","edit",secret,true,value}; }
QImage capture(QRect area) {
    ++shots;
    QImage image(area.size(),QImage::Format_RGB32);
    image.fill(Qt::white);
    if (sample) {
        if (area.size()==size()) { ++fullShots; if (!value.isEmpty()) ++afterWrite; }
        QPainter paint(&image);
        paint.translate(-area.topLeft());
        paint.fillRect(QRect(QPoint{},size()),QColor("#edf2fb"));
        paint.setFont(QFont("Segoe UI",23));
        paint.drawText(field.translated(0,-90),Qt::AlignLeft|Qt::AlignVCenter,"Meeting title");
        paint.fillRect(field,Qt::white);
        paint.setPen(QPen(active.window==second ? Qt::blue : Qt::darkGray,4));
        paint.drawRect(field);
        paint.drawText(field.adjusted(15,0,-10,0),Qt::AlignLeft|Qt::AlignVCenter,value);
    }
    return image;
}
bool move(QPoint pt) { mouse=pt; return true; }
QString inject(const Action &a,Identity destination) {
    if (sample && ((a.kind==Kind::Click && !field.contains(a.point)) ||
                   (a.kind==Kind::Type && active.window!=second))) return "Missed simulated field";
    events.append(a);
    if (a.kind==Kind::Type) value+=a.text;
    if (a.kind==Kind::Click) active=destination;
    if (a.kind==Kind::Type && changeAfterCharacter) active={second,second,2};
    return {};
}
void reset() {
    sample=false; fullShots=afterWrite=0; value.clear(); clickable=true; events.clear(); mouse={40,40}; active={first,first,1}; secret=false; changeAfterCharacter=false; shots=0;
}
}
