#pragma once
#include <qt_windows.h>
#include <QRect>
#include <vector>
#include "core/policy/action.h"
namespace hug {
// Construct the entire sequence before checking foreground and committing it once.
QString submitEvents(std::vector<INPUT> &events, Kind kind);
std::vector<INPUT> inputSequence(const Action &action, QRect client, QRect desktop);
}
