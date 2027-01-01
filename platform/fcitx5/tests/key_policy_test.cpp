#include "key_policy.h"

using xnheime::KeyActionKind;
using xnheime::KeyIdentity;
using xnheime::KeyModifiers;
using xnheime::RepeatSuppressor;
using xnheime::SpecialKey;

namespace {

KeyModifiers plain(bool repeat = false) {
    KeyModifiers modifiers;
    modifiers.repeat = repeat;
    return modifiers;
}

KeyModifiers shift(bool repeat = false) {
    KeyModifiers modifiers;
    modifiers.shift = true;
    modifiers.repeat = repeat;
    return modifiers;
}

KeyModifiers capsLock(bool withShift = false, bool repeat = false) {
    KeyModifiers modifiers;
    modifiers.capsLock = true;
    modifiers.shift = withShift;
    modifiers.repeat = repeat;
    return modifiers;
}

KeyModifiers shortcut(bool repeat = false) {
    KeyModifiers modifiers;
    modifiers.applicationShortcut = true;
    modifiers.repeat = repeat;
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

    // Auto-repeated composition keys are swallowed so high-load key repeat
    // bursts cannot flood preedit or trigger four-key auto-commits.
    if (xnheime::keyAction(SpecialKey::None, "u", plain(true), true, 3).kind !=
            KeyActionKind::Ignore ||
        xnheime::keyAction(SpecialKey::None, "u", plain(true), false, 0).kind !=
            KeyActionKind::Ignore ||
        xnheime::keyAction(SpecialKey::None, ";", plain(true), false, 0).kind !=
            KeyActionKind::Ignore ||
        xnheime::keyAction(SpecialKey::None, " ", plain(true), true, 3).kind !=
            KeyActionKind::Ignore ||
        xnheime::keyAction(SpecialKey::Return, "", plain(true), true, 3).kind !=
            KeyActionKind::Ignore ||
        xnheime::keyAction(SpecialKey::Escape, "", plain(true), true, 3).kind !=
            KeyActionKind::Ignore ||
        xnheime::keyAction(SpecialKey::None, "A", shift(true), true, 3).kind !=
            KeyActionKind::Ignore) {
        return 20;
    }

    // Deletion, candidate navigation, shortcuts, and idle non-code keys stay
    // repeatable when held down intentionally.
    if (xnheime::keyAction(SpecialKey::Backspace, "\b", plain(true), true, 3)
                .kind != KeyActionKind::DeleteBackward ||
        xnheime::keyAction(SpecialKey::Backspace, "\b", plain(true), false, 0)
                .kind != KeyActionKind::PassThrough ||
        xnheime::keyAction(SpecialKey::Down, "", plain(true), true, 10).kind !=
            KeyActionKind::MoveCandidate ||
        xnheime::keyAction(SpecialKey::None, "=", plain(true), true, 10).kind !=
            KeyActionKind::MoveCandidate ||
        xnheime::keyAction(SpecialKey::Return, "", plain(true), false, 0)
                .kind != KeyActionKind::PassThrough ||
        xnheime::keyAction(SpecialKey::None, " ", plain(true), false, 0).kind !=
            KeyActionKind::InputText ||
        xnheime::keyAction(SpecialKey::None, "A", shift(true), false, 0).kind !=
            KeyActionKind::InsertDirect ||
        xnheime::keyAction(SpecialKey::None, "a", capsLock(false, true), false,
                           0)
                .kind != KeyActionKind::InsertDirect ||
        xnheime::keyAction(SpecialKey::None, "z", shortcut(true), false, 0)
                .kind != KeyActionKind::PassThrough) {
        return 21;
    }

    // A commit/cancel press that ended a composition keeps suppressing its own
    // repeats until released, so Return/Space/digits cannot leak into the app.
    RepeatSuppressor suppressor;
    const KeyIdentity uKey{30, 'u'};
    const KeyIdentity spaceKey{65, ' '};
    const KeyIdentity returnKey{36, '\r'};
    suppressor.recordPress(uKey, KeyActionKind::InputText, false, true);
    if (!suppressor.shouldIgnore(uKey, true, false) ||
        suppressor.shouldIgnore(uKey, false, false) ||
        suppressor.shouldIgnore(uKey, true, true)) {
        return 22;
    }
    // Pressing Space to commit replaces the tracked key; releasing the earlier
    // 'u' key during rollover does not clear suppression for Space.
    suppressor.recordPress(spaceKey, KeyActionKind::InputText, true, false);
    suppressor.keyReleased(uKey);
    if (!suppressor.shouldIgnore(spaceKey, true, false)) {
        return 23;
    }
    suppressor.keyReleased(spaceKey);
    if (suppressor.shouldIgnore(spaceKey, true, false)) {
        return 24;
    }
    // Return committing code suppresses Return repeats even after going idle,
    // while Return pressed from idle stays repeatable.
    suppressor.recordPress(returnKey, KeyActionKind::CommitCode, true, false);
    if (!suppressor.shouldIgnore(returnKey, true, false)) {
        return 25;
    }
    suppressor.recordPress(returnKey, KeyActionKind::PassThrough, false, false);
    if (suppressor.shouldIgnore(returnKey, true, false)) {
        return 26;
    }
    // Hardware keycode matches even if Shift changed the keysym mid-hold.
    suppressor.recordPress(KeyIdentity{38, 'A'}, KeyActionKind::EnterInline,
                           true, true);
    if (!suppressor.shouldIgnore(KeyIdentity{38, 'a'}, true, false)) {
        return 27;
    }
    suppressor.reset();
    if (suppressor.shouldIgnore(KeyIdentity{38, 'a'}, true, false)) {
        return 28;
    }
    return 0;
}
