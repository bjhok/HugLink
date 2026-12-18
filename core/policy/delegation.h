#pragma once
#include "core/agent/evidence.h"

namespace hug {
// Permissions concern the effect of a proposed tool call, never the words in the chat.
inline bool automaticInput(const Action &a, const Control &c) {
    if (c.blocked) return false;
    if (a.kind==Kind::Move) return true;
    if (a.kind==Kind::Scroll) return c.role!="slider" && c.role!="combo box";
    if (c.id.isEmpty()) return false;
    const bool editor=c.role=="edit" || c.role=="document";
    if (a.kind==Kind::Click)
        return c.role=="tab" || c.role=="list item" || c.role=="tree item" || (editor && c.value.has_value());
    if (a.kind==Kind::Type)
        return c.focused && editor && c.value && c.value->trimmed().isEmpty() && validInputText(a.text);
    if (a.kind!=Kind::Press || !c.focused) return false;
    const auto chord=normalizeChord(a.text);
    if (chord=="ctrl+a") return editor;
    static const QStringList navigation{"ctrl+f","ctrl+home","ctrl+end","pageup","pagedown","home","end","tab","shift+tab","up","down","left","right"};
    return navigation.contains(chord);
}
}
