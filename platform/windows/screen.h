#pragma once
#include "automation.h"

namespace hug::screen {
// Unlike Target, this identity belongs to a single step, not the entire task.
struct Identity {
    HWND window{}, child{};
    DWORD pid{};
    bool operator==(const Identity &) const = default;
    explicit operator bool() const { return window && pid; }
};
QSize size();
std::optional<QPoint> cursor();
bool held();
Identity focus();
Identity hit(QPoint p);
bool canScroll(Identity origin,Identity destination);
Control inspectPoint(Identity expected,QPoint point);
Control inspectFocus(Identity expected);
QImage capture(QRect area);
bool move(QPoint p);
QString inject(const Action &action, Identity expected);
}
