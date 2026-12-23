#include "input.h"
#include <QHash>
#include <algorithm>

namespace hug {
namespace {
WORD virtualKey(const QString &key) {
    if (key=="-") return VK_OEM_MINUS;
    if (key=="=") return VK_OEM_PLUS;
    static const QHash<QString,WORD> keys{{"ctrl",VK_CONTROL},{"shift",VK_SHIFT},{"alt",VK_MENU},
        {"enter",VK_RETURN},{"tab",VK_TAB},{"escape",VK_ESCAPE},{"home",VK_HOME},{"end",VK_END},
        {"left",VK_LEFT},{"right",VK_RIGHT},{"up",VK_UP},{"down",VK_DOWN},
        {"pageup",VK_PRIOR},{"pagedown",VK_NEXT},{"insert",VK_INSERT},{"delete",VK_DELETE},{"space",VK_SPACE},{"backspace",VK_BACK}};
    if (key.size()>1 && key.startsWith('f')) return WORD(VK_F1+key.mid(1).toInt()-1);
    return key.size() == 1 ? key[0].toUpper().unicode() : keys.value(key);
}
}
std::vector<INPUT> inputSequence(const Action &a, QRect client, QRect desktop) {
    std::vector<INPUT> seq;
    if (a.kind == Kind::Type) {
        if (!validInputText(a.text)) return {};
        seq.reserve(a.text.size()*2);
        for (auto ch : a.text) {
            INPUT event{};
            event.type = INPUT_KEYBOARD;
            event.ki.wScan = ch.unicode();
            event.ki.dwFlags = KEYEVENTF_UNICODE;
            seq.push_back(event);
            event.ki.dwFlags |= KEYEVENTF_KEYUP;
            seq.push_back(event);
        }
    } else if (a.kind == Kind::Press) {
        const auto chord=normalizeChord(a.text);
        if (chord.isEmpty()) return {};
        for (const auto &key : chord.split('+')) {
            INPUT event{};
            event.type = INPUT_KEYBOARD;
            event.ki.wVk = virtualKey(key);
            if (!event.ki.wVk) return {};
            if ((event.ki.wVk >= VK_PRIOR && event.ki.wVk <= VK_DOWN) || event.ki.wVk==VK_INSERT || event.ki.wVk==VK_DELETE) event.ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
            seq.push_back(event);
        }
        for (auto i = seq.size(); i>0; --i) {
            auto release = seq[i-1];
            release.ki.dwFlags |= KEYEVENTF_KEYUP;
            seq.push_back(release);
        }
    } else if (a.pointer()) {
        const QPoint start = client.topLeft()+a.point, end = client.topLeft()+a.end;
        if (!client.contains(start) || !desktop.contains(start)) return {};
        const auto normalize = [&](int value, int origin, int extent) -> LONG {
            if (extent <= 1) return 0;
            const auto offset = qBound<qint64>(0, qint64(value) - origin, qint64(extent - 1));
            // Windows maps an absolute value to floor(value * extent / 65536).
            // Aim at the middle of the physical pixel, including negative origins.
            return LONG(qMin<qint64>(65535,((2*offset+1)*32768)/extent));
        };
        auto move = [&](QPoint p) {
            INPUT event{};
            event.type = INPUT_MOUSE;
            event.mi.dx = normalize(p.x(), desktop.x(), desktop.width());
            event.mi.dy = normalize(p.y(), desktop.y(), desktop.height());
            event.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK | MOUSEEVENTF_MOVE_NOCOALESCE;
            seq.push_back(event);
        };
        move(start);
        if (a.kind==Kind::Move) return seq;
        INPUT event{};
        event.type = INPUT_MOUSE;
        if (a.kind == Kind::Scroll) {
            if (a.amount == 0 || a.amount < -10 || a.amount > 10) return {};
            event.mi.dwFlags = MOUSEEVENTF_WHEEL;
            event.mi.mouseData = DWORD(-a.amount * WHEEL_DELTA);
            seq.push_back(event);
        } else {
            const bool right=a.kind==Kind::RightClick;
            event.mi.dwFlags = right ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN;
            seq.push_back(event);
            if (a.kind == Kind::Drag) {
                if (start == end || !client.contains(end) || !desktop.contains(end)) return {};
                const auto count = std::clamp((end-start).manhattanLength()/12, 4, 48);
                // Keep down, path and up together. Ease the spatial samples
                // near both endpoints without holding a button across timers.
                for (int i=1; i<=count; ++i) {
                    const double t=double(i)/count;
                    move(start + (end-start)*(t*t*(3.0-2.0*t)));
                }
            }
            event.mi.dwFlags = right ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP;
            seq.push_back(event);
            if (a.kind==Kind::DoubleClick) {
                event.mi.dwFlags=MOUSEEVENTF_LEFTDOWN;
                seq.push_back(event);
                event.mi.dwFlags=MOUSEEVENTF_LEFTUP;
                seq.push_back(event);
            }
        }
    }
    return seq;
}
QString submitEvents(std::vector<INPUT> &events, Kind kind) {
    const auto count=UINT(events.size());
    if (!count) return QStringLiteral("无有效输入");
    SetLastError(ERROR_SUCCESS);
    const UINT sent=SendInput(count,events.data(),sizeof(INPUT));
    if (sent==count) return {};
    const DWORD error=GetLastError();
    // Never replay a partial sequence. Release only buttons/keys pressed by this sequence.
    if (sent && events.front().type==INPUT_MOUSE) {
        bool down=false;
        for (UINT i=0;i<sent;++i) {
            auto flags=events[i].mi.dwFlags;
            if (flags & (MOUSEEVENTF_LEFTDOWN|MOUSEEVENTF_RIGHTDOWN)) down=true;
            if (flags & (MOUSEEVENTF_LEFTUP|MOUSEEVENTF_RIGHTUP)) down=false;
        }
        if (down) SendInput(1,&events.back(),sizeof(INPUT));
    } else if (sent) {
        for (UINT i=sent;i<count;++i) {
            if ((events[i].ki.dwFlags&KEYEVENTF_KEYUP) && (kind==Kind::Type ? i==sent : count-i<=sent))
                SendInput(1,&events[i],sizeof(INPUT));
        }
    }
    return QStringLiteral("系统只接收了 %1/%2 个事件（错误 %3），请检查窗口权限，不自动重发").arg(sent).arg(count).arg(error);
}
}
