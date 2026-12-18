#pragma once
#include "desktop.h"
namespace hug {
// Read only the selection belonging to the bound Office window. Never use the ROT/ActiveDocument.
QString officeSelection(const Target &window);
#ifdef HUG_NATIVE
QString excelSelection(const VARIANT &value);
#endif
}
