#include "session.h"
#include "core/logging.h"
#include <QAbstractNativeEventFilter>
#include <QCoreApplication>

// Only observe the Windows input timestamp. No keystroke contents or global
// input hooks. Explicitly resync after HugLink's own input and user approval.
class InputGuard final : public QAbstractNativeEventFilter {
public:
    InputGuard(Session &owner, HWND handle) : session(owner), window(handle) {
        if (window) {
            for (const auto key : {VK_F8,VK_F9}) {
                if (RegisterHotKey(window,stopId,MOD_NOREPEAT,key)) {
                    registered=key==VK_F8 ? QStringLiteral("F8") : QStringLiteral("F9");
                    break;
                }
                const auto error=GetLastError();
                hug::log("hug.session")->warn(QStringLiteral("F%1 全局停止键注册失败 · Windows 错误码 %2")
                    .arg(key-VK_F1+1).arg(error));
                if (error!=ERROR_HOTKEY_ALREADY_REGISTERED) break;
            }
        }
        QCoreApplication::instance()->installNativeEventFilter(this);
        sync();
    }
    ~InputGuard() override {
        if (!registered.isEmpty()) UnregisterHotKey(window,stopId);
        if (auto app=QCoreApplication::instance()) app->removeNativeEventFilter(this);
    }
    bool nativeEventFilter(const QByteArray &,void *message,qintptr *result) override {
        const auto msg=static_cast<MSG *>(message);
        if (!window || msg->hwnd!=window) return false;
        if (msg->message==WM_HOTKEY && !registered.isEmpty() && msg->wParam==stopId) {
            // cancel() also removes this filter. Defer it until dispatch returns.
            QMetaObject::invokeMethod(&session,&Session::cancel,Qt::QueuedConnection);
            *result=0;
            return true;
        }
        if (msg->message==WM_MOUSEACTIVATE && session.controlling()) {
            *result=MA_NOACTIVATE; // deliver the click without stealing the target's focus
            return true;
        }
        return false;
    }
    bool sync() {
        LASTINPUTINFO last{sizeof(last)};
        if (!GetLastInputInfo(&last)) return false;
        const auto before=position;
        position=hug::screen::cursor();
        if (last.dwTime==stamp) return false;
        stamp=last.dwTime;
        // Coarse classification only. A wheel event or a short click may
        // look like stationary input, so keep the longer quiet interval.
        moved=position && before && before!=position;
        buttonDown=((GetAsyncKeyState(VK_LBUTTON)|GetAsyncKeyState(VK_RBUTTON)|
                     GetAsyncKeyState(VK_MBUTTON))&0x8000)!=0;
        return true;
    }
    bool onBar() const {
        if (!window || !position) return false;
        return GetAncestor(WindowFromPoint({position->x(),position->y()}),GA_ROOT)==window;
    }
    std::optional<QPoint> position;
    bool moved=false,buttonDown=false;
    QString registered;
private:
    static constexpr int stopId=0x4821;
    Session &session;
    HWND window;
    DWORD stamp=0;
};

bool Session::installInputGuard() {
    inputGuard=std::make_shared<InputGuard>(*this,bar);
    emergencyKey=inputGuard->registered;
    hug::log("hug.session")->info(emergencyKey.isEmpty() ? QStringLiteral("未注册全局停止键，仅支持界面停止")
                                                        : QStringLiteral("%1 全局停止键注册成功").arg(emergencyKey));
    return true;
}
void Session::removeInputGuard() {
    inputGuard.reset();
    emergencyKey.clear();
}
void Session::syncInput() {
    if (inputGuard) inputGuard->sync();
}
bool Session::externalInput() {
    // While a proposal is pending the user must be able to reach Approve.
    // Its target is independently revalidated by commitDisplay().
    if (!inputGuard || !inputGuard->sync()) return false;
    if (awaitingApproval() && (inputGuard->onBar() || (inputGuard->moved && !inputGuard->buttonDown)))
        return false;
    display.quietMs=inputGuard->buttonDown ? 500 : inputGuard->moved ? 180 : 360;
    return true;
}
