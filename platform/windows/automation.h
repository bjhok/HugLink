#pragma once
#include "desktop.h"
#include "core/agent/tree.h"
#include "core/agent/evidence.h"
namespace hug {
Control inspectScreenPoint(HWND window,DWORD pid,QPoint point);
Control inspectKeyboardFocus(HWND window,DWORD pid);
Tree readTree(const Target &target);
// Probe the focused element, or the exact desktop point for a proposed click.
Control inspect(const Target &target, std::optional<QPoint> point = {});
}
