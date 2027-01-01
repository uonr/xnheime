#ifndef FCITX5_XNHEIME_KEY_POLICY_H
#define FCITX5_XNHEIME_KEY_POLICY_H

#include <cstdint>
#include <optional>
#include <string>
#include <utility>

namespace xnheime {

enum class SpecialKey {
    None,
    Return,
    Escape,
    Tab,
    Backspace,
    Left,
    Right,
    Up,
    Down,
    PageUp,
    PageDown,
    Delete,
};

enum class KeyActionKind {
    PassThrough,
    InputText,
    DeleteBackward,
    InsertDirect,
    EnterInline,
    Commit,
    CommitCode,
    Cancel,
    MoveCandidate,
    CommitAndPassThrough,
    // Swallows the key without changing the composition.
    Ignore,
};

struct KeyAction {
    KeyAction() = default;
    KeyAction(KeyActionKind kind, std::string text = {}, int32_t offset = 0)
        : kind(kind), text(std::move(text)), offset(offset) {}

    KeyActionKind kind = KeyActionKind::PassThrough;
    std::string text;
    int32_t offset = 0;
};

// Keysyms such as Delete, Linefeed and Clear translate to control characters,
// which are keys to act on rather than text to type.
inline bool isControlText(const std::string &text) {
    return text.size() == 1 &&
           (static_cast<unsigned char>(text[0]) < 0x20 || text[0] == 0x7f);
}

inline bool isAsciiLetter(const std::string &text) {
    return text.size() == 1 &&
           ((text[0] >= 'a' && text[0] <= 'z') ||
            (text[0] >= 'A' && text[0] <= 'Z'));
}

struct KeyModifiers {
    bool shift = false;
    bool capsLock = false;
    // Ctrl, Alt, Super and the like: the key is meant for the application.
    bool applicationShortcut = false;
    bool repeat = false;
};

struct KeyIdentity {
    int code = 0;
    uint32_t sym = 0;

    bool matches(const KeyIdentity &other) const {
        if (code != 0 && other.code != 0) {
            return code == other.code;
        }
        return sym != 0 && sym == other.sym;
    }
};

// Navigation, deletion and pass-through keys remain repeatable when held down.
// Typing, candidate selection, commit and cancel actions do not: repeating them
// under system lag would flood the buffer or trigger four-key auto-commits.
inline bool actionAllowsRepeat(KeyActionKind kind) {
    switch (kind) {
    case KeyActionKind::PassThrough:
    case KeyActionKind::DeleteBackward:
    case KeyActionKind::MoveCandidate:
    case KeyActionKind::CommitAndPassThrough:
    case KeyActionKind::Ignore:
        return true;
    case KeyActionKind::InputText:
    case KeyActionKind::InsertDirect:
    case KeyActionKind::EnterInline:
    case KeyActionKind::Commit:
    case KeyActionKind::CommitCode:
    case KeyActionKind::Cancel:
        return false;
    }
    return false;
}

// Tracks a held key whose initial press participated in composition, so its
// auto-repeats stay swallowed even after the press transitioned back to idle
// (for example, Return committing code or Space/digits selecting a candidate).
class RepeatSuppressor {
public:
    bool shouldIgnore(KeyIdentity key, bool repeat,
                      bool applicationShortcut) const {
        return repeat && !applicationShortcut && suppressed_ &&
               suppressed_->matches(key);
    }

    void recordPress(KeyIdentity key, KeyActionKind action, bool wasComposing,
                     bool isComposing) {
        if ((wasComposing || isComposing) && !actionAllowsRepeat(action)) {
            suppressed_ = key;
        } else {
            suppressed_.reset();
        }
    }

    void keyReleased(KeyIdentity key) {
        if (suppressed_ && suppressed_->matches(key)) {
            suppressed_.reset();
        }
    }

    void reset() { suppressed_.reset(); }

private:
    std::optional<KeyIdentity> suppressed_;
};

// Letters typed with Caps Lock on are written as they are, like Shift+letter.
// Their case follows Caps Lock and Shift rather than the keysym, which differs
// between keyboard layouts and frontends.
inline std::string capsLockLetter(const std::string &letter, bool shift) {
    const char character = letter[0];
    const bool upper = !shift;
    if (upper && character >= 'a' && character <= 'z') {
        return std::string(1, static_cast<char>(character - 'a' + 'A'));
    }
    if (!upper && character >= 'A' && character <= 'Z') {
        return std::string(1, static_cast<char>(character - 'A' + 'a'));
    }
    return letter;
}

inline KeyAction resolveKeyAction(SpecialKey key, std::string text,
                                  KeyModifiers modifiers, bool composing,
                                  uint32_t candidateCount) {
    if (modifiers.applicationShortcut) {
        // Finish the composition first, so the shortcut acts on the text the
        // user sees instead of leaving stale marked text behind.
        return {composing ? KeyActionKind::CommitAndPassThrough
                          : KeyActionKind::PassThrough};
    }

    switch (key) {
    case SpecialKey::Return:
        if (candidateCount > 0) {
            return {KeyActionKind::CommitCode};
        }
        return {composing ? KeyActionKind::Commit
                          : KeyActionKind::PassThrough};
    case SpecialKey::Escape:
    case SpecialKey::Tab:
        return {composing ? KeyActionKind::Cancel
                          : KeyActionKind::PassThrough};
    case SpecialKey::Backspace:
        return {composing ? KeyActionKind::DeleteBackward
                          : KeyActionKind::PassThrough};
    case SpecialKey::Left:
    case SpecialKey::Right:
    case SpecialKey::Up:
    case SpecialKey::Down:
        if (candidateCount > 1) {
            const int32_t offset = key == SpecialKey::Left    ? -1
                                   : key == SpecialKey::Right ? 1
                                   : key == SpecialKey::Up    ? -9
                                                              : 9;
            return {KeyActionKind::MoveCandidate, {}, offset};
        }
        return {composing ? KeyActionKind::CommitAndPassThrough
                          : KeyActionKind::PassThrough};
    case SpecialKey::PageUp:
    case SpecialKey::PageDown:
        if (candidateCount > 1) {
            return {KeyActionKind::MoveCandidate, {},
                    key == SpecialKey::PageUp ? -9 : 9};
        }
        return {composing ? KeyActionKind::CommitAndPassThrough
                          : KeyActionKind::PassThrough};
    case SpecialKey::Delete:
        // There is nothing after the cursor inside the marked text.
        return {composing ? KeyActionKind::Ignore : KeyActionKind::PassThrough};
    case SpecialKey::None:
        break;
    }

    if (candidateCount > 1) {
        if (text == "-" || text == "[") {
            return {KeyActionKind::MoveCandidate, {}, -9};
        }
        if (text == "=" || text == "]") {
            return {KeyActionKind::MoveCandidate, {}, 9};
        }
    }
    if (text.empty() || isControlText(text)) {
        // Navigation, function and other non-text keys: finish the
        // composition so the key acts on what the user sees.
        return {composing ? KeyActionKind::CommitAndPassThrough
                          : KeyActionKind::PassThrough};
    }
    if (isAsciiLetter(text) && (modifiers.shift || modifiers.capsLock)) {
        if (modifiers.capsLock) {
            text = capsLockLetter(text, modifiers.shift);
        }
        return {composing ? KeyActionKind::EnterInline
                          : KeyActionKind::InsertDirect,
                std::move(text)};
    }
    return {KeyActionKind::InputText, std::move(text)};
}

inline KeyAction keyAction(SpecialKey key, std::string text,
                           KeyModifiers modifiers, bool composing,
                           uint32_t candidateCount) {
    auto action = resolveKeyAction(key, std::move(text), modifiers, composing,
                                   candidateCount);
    if (modifiers.repeat && !actionAllowsRepeat(action.kind) &&
        (composing ||
         (action.kind == KeyActionKind::InputText &&
          (isAsciiLetter(action.text) || action.text == ";")))) {
        return {KeyActionKind::Ignore};
    }
    return action;
}

} // namespace xnheime

#endif
