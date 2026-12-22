#pragma once
#include <qt_windows.h>
#include "core/agent/office.h"
namespace hug {
// Resolve only known desktop programs. No PATH, command parsing or shell evaluation.
QString applicationPath(OfficeTool tool);
bool matchesApplication(DWORD pid, OfficeTool tool, const QString &name = {});
bool matchesExecutable(const QString &file, OfficeTool tool, const QString &name = {});
QString searchQuery(OfficeTool tool, const QString &name);
bool beginWindowsSearch();
HWND searchForeground();
bool typeSearchQuery(HWND search, const QString &name);
bool submitSearch(HWND search);
}
