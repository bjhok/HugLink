// Link only into tests whose input is simulated. Do not observe or intercept real keystrokes.
#include "apps/desktop/session.h"
bool Session::installInputGuard() { return true; }
void Session::removeInputGuard() {}
void Session::syncInput() {}
bool Session::externalInput() {
    const bool take=property("simulateTakeover").toBool();
    if (take) setProperty("simulateTakeover",false);
    return take;
}
