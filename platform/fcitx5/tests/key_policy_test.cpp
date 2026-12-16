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

    // Delete reaches the application unchanged when idle; it used to be
    // translated to "\x7f" and turned into a backspace.
    if (xnheime::keyAction(SpecialKey::Delete, "\x7f", plain(), false, 0).kind !=
        KeyActionKind::PassThrough) {
        return 12;
    }
    if (xnheime::keyAction(SpecialKey::Delete, "\x7f", plain(), true, 3).kind !=
        KeyActionKind::Ignore) {
        return 13;
    }
    // Other control characters are never typed as text.
    for (const char *control : {"\n", "\x0b", "\r"}) {
        if (xnheime::keyAction(SpecialKey::None, control, plain(), false, 0)
                .kind != KeyActionKind::PassThrough) {
            return 14;
        }
        if (xnheime::keyAction(SpecialKey::None, control, plain(), true, 3)
                .kind != KeyActionKind::CommitAndPassThrough) {
            return 15;
        }
    }
    // Non-text keys such as Home finish the composition before acting.
    if (xnheime::keyAction(SpecialKey::None, "", plain(), true, 3).kind !=
            KeyActionKind::CommitAndPassThrough ||
        xnheime::keyAction(SpecialKey::None, "", plain(), false, 0).kind !=
            KeyActionKind::PassThrough) {
        return 16;
    }
    const auto pageDown =
        xnheime::keyAction(SpecialKey::PageDown, "", plain(), true, 20);
    const auto pageUp =
        xnheime::keyAction(SpecialKey::PageUp, "", plain(), true, 20);
    if (pageDown.kind != KeyActionKind::MoveCandidate || pageDown.offset != 9 ||
        pageUp.kind != KeyActionKind::MoveCandidate || pageUp.offset != -9) {
        return 17;
    }
    if (xnheime::keyAction(SpecialKey::PageDown, "", plain(), false, 0).kind !=
        KeyActionKind::PassThrough) {
        return 18;
    }
    if (xnheime::keyAction(SpecialKey::Backspace, "\b", plain(), true, 3).kind !=
            KeyActionKind::DeleteBackward ||
        xnheime::keyAction(SpecialKey::Backspace, "\b", plain(), false, 0).kind !=
            KeyActionKind::PassThrough) {
        return 19;
    }
    return 0;
}
