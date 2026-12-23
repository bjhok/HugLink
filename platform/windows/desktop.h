#pragma once
#include <qt_windows.h>
#include <QImage>
#include <QRect>
#include "core/policy/action.h"

namespace hug {
struct WindowChoice {
    HWND handle{};
    DWORD process{};
    QString title;
    QString marker;
    bool pin();
    void unpin();
    static QList<WindowChoice> available();
    bool matches() const;
    bool activate() const;
};
struct Target {
    HWND window{};
    HWND focus{};
    DWORD pid{};
    QRect area;
    QString title;
    QString marker;
    static std::optional<Target> bind(HWND expected);
    bool current(bool checkFocus = true) const;
    void release() const;
    QImage capture() const;
    mutable QString inputError;
    mutable bool occluded=false;
    bool uncovered(const Action &action) const;
    bool submit(const Action &action) const;
};
}
