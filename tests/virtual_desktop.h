#pragma once
// Test-only link replacements; compile in one translation unit per test binary.
#include "apps/desktop/session.h"
#include "platform/windows/apps.h"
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
static int searches=0, confirmations=0;
static QString query;
static bool searchFocused=true;
bool beginWindowsSearch() { ++searches; return true; }
HWND searchForeground() { return searchFocused ? first : nullptr; }
bool typeSearchQuery(HWND window,const QString &text) { query=text; return window==first; }
bool submitSearch(HWND window) {
    if (window!=searchForeground()) return false;
    ++confirmations; selected=first; return true;
}
static QString browserTitle;
static int coveredChecks=0;
static QString documentId="doc";
bool matchesApplication(DWORD pid,OfficeTool tool,const QString &name) {
    if (tool==OfficeTool::Browser && pid==1) return !browserTitle.isEmpty();
    return (pid==2 && tool==OfficeTool::OpenExcel) || (pid==1 && confirmations && name=="微信");
}
Foreground::Foreground() = default;
Foreground::~Foreground() = default;
std::optional<WindowChoice> Foreground::previous(bool) const { return WindowChoice::available().first(); }
std::optional<WindowChoice> Foreground::current() const {
    return WindowChoice::available().at(selected.load()==second ? 1 : 0);
}
bool Foreground::unchanged(const WindowChoice &) const { return true; }

QList<WindowChoice> WindowChoice::available() { return {{first,1,browserTitle.isEmpty()?QString("Browser"):browserTitle},{second,2,"Workbook"}}; }
bool WindowChoice::pin() { ++grants; marker = "test"; return true; }
void WindowChoice::unpin() { --grants; marker.clear(); }
bool WindowChoice::matches() const { return marker=="test" || (handle==first && !browserTitle.isEmpty() && title==browserTitle); }
bool WindowChoice::activate() const { selected = handle; return marker.isEmpty() || matches(); }
std::optional<Target> Target::bind(HWND expected) {
    if (selected.load()!=expected || (delayed>0 && delayed--)) return {};
    const auto handle = selected.load();
    return Target{handle,handle,1,{0,0,320,200},handle==first ? (browserTitle.isEmpty()?QString("Browser"):browserTitle) : QString("Workbook")};
}
void Target::release() const {}
bool Target::current(bool strict) const {
    return selected.load()==window && (!strict || window!=first || browserTitle.isEmpty() || title==browserTitle);
}
bool Target::uncovered(const Action &) const {
    if (coveredChecks<=0) return true;
    --coveredChecks;
    return false;
}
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
static bool adjacentButtons=false;
static bool optionsPage=false;
static std::atomic<int> checkedMask=0;
static const QRect choices[]={{50,50,25,25},{50,110,25,25}};
static bool editHint=false;
static bool formPage=false;
Tree readTree(const Target &) {
    if (formPage) return {{{1,"part","edit","","","",{100,100,81,31},true,true},
        {2,"hint","text","Location","","",{220,592,190,20},true,true},
        {2,"next","button","Next","","",{450,640,80,30},true,true},
        {2,"location","edit","","","",{200,585,335,35},true,true}}};
    if (editHint) return {{{0,"editor","edit","","","",{100,100,81,31},true,true}}};
    if (optionsPage) {
        Tree tree;
        for (int i=0;i<2;++i)
            tree.nodes.append(Node{0,QString::number(i),"checkbox",i ? "Beta" : "Alpha","","",choices[i],true,true,
                                   bool(checkedMask.load() & (1<<i))});
        return tree;
    }
    if (adjacentButtons) return {{{0,"editor","button","Jump","","",{100,100,81,31},true,true},
                                  {0,"other","button","Remove","","",{181,100,81,31},true,true}}};
    return {{{0,documentId,"document","Budget","sheet","",{0,0,320,200},true,true}}};
}
}

// Replace the entire primary driver, including screen capture. No real input in CTest.
namespace hug::screen {
static QPoint mouse{40,40};
static QList<QPoint> pathPoints;
static bool divertPointer=false;
static Identity active{first,first,1};
static QList<Action> events;
static std::atomic<bool> secret=false, darkScene=false;
static int unavailablePoints=0;
static int blockFocusOnRead=0;
static QString value;
static bool clickable=true;
static bool sample=false;
static QRect field{625,335,500,110};
static QSize displaySize{1200,800};
static std::optional<QPoint> observedClick;
static bool geometryAvailable=true;
static int changedCrops{};
static QString pointLabel;
static bool replaceControl=false,replacePixels=false;
static int hoverTintSamples=0, hoverFlickerFrame=0, transientPeers=0;
static bool hoverFlicker=false;
static bool hoverRefine=false;
static QString hoverChildRole;
static QRect hoverBaseBounds, hoverChildBounds;
static int fullShots{};
static int afterWrite{};
Control inspectPoint(Identity,QPoint p) {
    if (formPage) {
        if (p.y()<200) return {"part","edit"};
        Control editor{"location","edit",false,false,QString{}};
        editor.screenBounds={200,585,335,35};
        if (mouse==p) return editor;
        Control hint{"hint","text"};
        hint.label="Location";
        hint.screenBounds={220,592,190,20};
        hint.ancestors={"location"};
        return hint;
    }
    if (optionsPage) for (int i=0;i<2;++i) if (choices[i].contains(p)) {
        Control c{QString::number(i),"checkbox"};
        c.toggle=bool(checkedMask.load() & (1<<i));
        c.label=i ? "Beta" : "Alpha";
        return c;
    }
    if (hoverRefine) {
        if (mouse==p && !hoverChildRole.isEmpty()) {
            Control c{"child",hoverChildRole,false,false};
            c.label=pointLabel;
            c.screenBounds=hoverChildBounds;
            c.ancestors.append("doc");
            return c;
        }
        Control c{"doc","document",false,true};
        c.label="";
        c.screenBounds=hoverBaseBounds;
        return c;
    }
    if (unavailablePoints>0) { --unavailablePoints; return Control::unavailable(); }
    if (sample && !field.contains(p)) return {"background","pane"};
    Control control{"editor",clickable ? "edit" : "button",false,false,QString{}};
    if (sample && geometryAvailable) control.screenBounds=field;
    control.label=pointLabel;
    if (mouse==p && (replaceControl || transientPeers>0)) {
        if (transientPeers>0) --transientPeers;
        control.id="replacement";
    }
    return control;
}
static bool changeAfterCharacter=false;
static std::atomic<int> shots{};
QSize size() { return displaySize; }
std::optional<QPoint> cursor() { return mouse; }
bool held() { return false; }
Identity focus() { return active; }
bool canScroll(Identity origin,Identity destination) { return origin==active && origin.window==destination.window; }
Identity hit(QPoint pt) { return pt.x()>600 ? Identity{second,second,2}:Identity{first,first,1}; }
Control inspectFocus(Identity target) {
    if (formPage && !events.isEmpty()) return {"location","edit",false,true,value};
    if (blockFocusOnRead>0 && --blockFocusOnRead==0) return Control::unavailable();
    if (sample && target.window!=second) return {"background","pane",false,true};
    return {"editor","edit",secret,true,value}; }
QImage capture(QRect area) {
    ++shots;
    QImage image(area.size(),QImage::Format_RGB32);
    image.fill(darkScene ? Qt::black : Qt::white);
    if (optionsPage) {
        QPainter painter(&image);
        painter.translate(-area.topLeft());
        for (int i=0;i<2;++i) {
            painter.fillRect(choices[i],(checkedMask.load() & (1<<i)) ? Qt::blue : Qt::lightGray);
            painter.drawText(choices[i].topLeft()+QPoint(40,18),i ? "Beta" : "Alpha");
        }
    }
    if (hoverTintSamples>0 && area.size()!=size() && area.center()==mouse) {
        image.fill(qRgb(231,239,255));
        --hoverTintSamples;
    }
    if (hoverFlicker && area.size()!=size() && area.center()==mouse) {
        image.fill((++hoverFlickerFrame % 2) ? qRgb(231,239,255) : qRgb(238,244,255));
    }
    if (replacePixels && area.size()!=size() && area.center()==mouse)
        image.setPixelColor(image.rect().center(),Qt::black);
    if (area.size()!=size() && changedCrops>0) {
        --changedCrops;
        image.setPixelColor(image.rect().center(),Qt::black);
    }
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
bool move(QPoint pt) {
    mouse=pt;
    pathPoints.append(pt);
    if (divertPointer) mouse={5,5};
    return true;
}
QString inject(const Action &a,Identity destination) {
    if (sample && a.kind==Kind::Click) observedClick=a.point;
    if (sample && ((a.kind==Kind::Click && !field.contains(a.point)) ||
                   (a.kind==Kind::Type && active.window!=second))) return "Missed simulated field";
    events.append(a);
    if (optionsPage && a.kind==Kind::Click)
        for (int i=0;i<2;++i) if (choices[i].contains(a.point)) checkedMask.fetch_xor(1<<i);
    if (a.kind==Kind::Type) value+=a.text;
    if (a.kind==Kind::Click) active=destination;
    if (a.kind==Kind::Type && changeAfterCharacter) active={second,second,2};
    return {};
}
void reset() {
    displaySize={1200,800}; observedClick.reset(); geometryAvailable=true;
    optionsPage=false; checkedMask=0;
    pathPoints.clear(); divertPointer=false;
    unavailablePoints=blockFocusOnRead=0;
    pointLabel.clear(); replaceControl=replacePixels=false; hoverTintSamples=hoverFlickerFrame=transientPeers=0; hoverFlicker=false;
    hoverRefine=false; hoverChildRole.clear(); hoverBaseBounds={}; hoverChildBounds={};
    changedCrops=0; sample=false; fullShots=afterWrite=0; value.clear(); clickable=true; events.clear(); mouse={40,40}; active={first,first,1}; secret=false; darkScene=false; changeAfterCharacter=false; shots=0;
}
}
