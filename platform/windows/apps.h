#pragma once
#include <qt_windows.h>
#include "core/agent/office.h"
namespace hug {
// Resolve only known desktop programs. No PATH, command parsing or shell evaluation.
QString applicationPath(OfficeTool tool);
bool matchesApplication(DWORD pid, OfficeTool tool);
bool openDesktopApplication(OfficeTool tool);
bool searchWindowsApplication(const QString &name);
}
