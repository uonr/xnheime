#include "key_policy.h"

using xnheime::KeyActionKind;
using xnheime::KeyModifiers;
using xnheime::SpecialKey;

namespace {

KeyModifiers plain() { return {}; }

KeyModifiers shift() {
    KeyModifiers modifiers;
    modifiers.shift = true;
    return modifiers;
}

KeyModifiers capsLock(bool withShift = false) {
    KeyModifiers modifiers;
    modifiers.capsLock = true;
    modifiers.shift = withShift;
    return modifiers;
}

KeyModifiers shortcut() {
    KeyModifiers modifiers;
    modifiers.applicationShortcut = true;
    return modifiers;
}

} // namespace

int main() {
    for (const char *key : {"-", "["}) {
        const auto action =
            xnheime::keyAction(SpecialKey::None, key, plain(), true, 10);
        if (action.kind != KeyActionKind::MoveCandidate || action.offset != -9) {
            return 1;
        }
    }
    for (const char *key : {"=", "]"}) {
        const auto action =
            xnheime::keyAction(SpecialKey::None, key, plain(), true, 10);
        if (action.kind != KeyActionKind::MoveCandidate || action.offset != 9) {
            return 2;
        }
    }

    // Shortcuts commit a composition before reaching the application.
    if (xnheime::keyAction(SpecialKey::None, "s", shortcut(), true, 10).kind !=
        KeyActionKind::CommitAndPassThrough) {
        return 3;
    }
    if (xnheime::keyAction(SpecialKey::Return, "", shortcut(), true, 10).kind !=
        KeyActionKind::CommitAndPassThrough) {
        return 4;
    }
    if (xnheime::keyAction(SpecialKey::None, "s", shortcut(), false, 0).kind !=
        KeyActionKind::PassThrough) {
        return 5;
    }

    const auto arrow =
        xnheime::keyAction(SpecialKey::Left, "", plain(), true, 1);
    if (arrow.kind != KeyActionKind::CommitAndPassThrough) {
        return 6;
    }
    const auto shifted =
        xnheime::keyAction(SpecialKey::None, "A", shift(), true, 10);
    if (shifted.kind != KeyActionKind::EnterInline || shifted.text != "A") {
        return 7;
    }

    // Caps Lock writes letters directly, in upper case unless Shift is held.
    const auto capsIdle =
        xnheime::keyAction(SpecialKey::None, "a", capsLock(), false, 0);
    if (capsIdle.kind != KeyActionKind::InsertDirect || capsIdle.text != "A") {
        return 8;
    }
    const auto capsComposing =
        xnheime::keyAction(SpecialKey::None, "A", capsLock(), true, 3);
    if (capsComposing.kind != KeyActionKind::EnterInline ||
        capsComposing.text != "A") {
        return 9;
    }
    const auto capsShift =
        xnheime::keyAction(SpecialKey::None, "A", capsLock(true), false, 0);
    if (capsShift.kind != KeyActionKind::InsertDirect || capsShift.text != "a") {
        return 10;
    }
    // Caps Lock leaves punctuation and digits to the engine.
    const auto capsDigit =
        xnheime::keyAction(SpecialKey::None, "1", capsLock(), true, 3);
    if (capsDigit.kind != KeyActionKind::InputText || capsDigit.text != "1") {
        return 11;
    }
    return 0;
}
