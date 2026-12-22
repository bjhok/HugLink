#pragma once
#include "desktop.h"
namespace hug {
// Remember only the previous external HWND and PID. Titles are read only on a desktop request.
class Foreground {
public:
    Foreground();
    ~Foreground();
    std::optional<WindowChoice> previous(bool primary=false) const;
    std::optional<WindowChoice> current() const;
    bool unchanged(const WindowChoice &choice) const;
private:
    HWINEVENTHOOK hook{};
    HWND last{};
    DWORD process{};
    void remember(HWND window);
    static void CALLBACK changed(HWINEVENTHOOK,DWORD,HWND,LONG,LONG,DWORD,DWORD);
};
}
