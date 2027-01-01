#include "engine.h"
#include "candidate_list.h"
#include "key_policy.h"
#include "paired_text.h"
#include <fcitx-utils/capabilityflags.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/keysym.h>
#include <fcitx-utils/log.h>
#include <fcitx-utils/misc.h>
#include <fcitx/addonmanager.h>
#include <fcitx/candidatelist.h>
#include <fcitx/event.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx/surroundingtext.h>
#include <fcitx/text.h>
#include <fcitx/userinterface.h>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace xnheime {
namespace {

FCITX_DEFINE_LOG_CATEGORY(xnheime_log, "xnheime");

std::filesystem::path dictionaryEditorPath() {
    return XNHEIME_DICTIONARY_EDITOR_COMMAND;
}

bool dictionaryEditorAvailable(const std::filesystem::path &editor) {
    std::error_code error;
    return std::filesystem::is_regular_file(editor, error);
}

// Starts the editor's GTK service ahead of time: a cold GTK start is slow
// enough to notice when adding an entry.
void prewarmDictionaryEditor() {
    const auto editor = dictionaryEditorPath();
    if (dictionaryEditorAvailable(editor)) {
        fcitx::startProcess({editor.string(), "__xnheime_service__"});
    }
}

DictionaryMode dictionaryMode(ConfigDictionaryMode mode) {
    switch (mode) {
    case ConfigDictionaryMode::Expert:
        return DictionaryMode::Expert;
    case ConfigDictionaryMode::Regular:
        return DictionaryMode::Regular;
    case ConfigDictionaryMode::Beginner:
        return DictionaryMode::Beginner;
    }
    return DictionaryMode::Expert;
}

// Matches the keysym alone: Shift+Return should still commit instead of
// inserting a carriage return. Ctrl, Alt and the like are shortcuts and are
// handled before this.
SpecialKey specialKey(const fcitx::Key &key) {
    switch (key.sym()) {
    case FcitxKey_Return:
    case FcitxKey_KP_Enter:
        return SpecialKey::Return;
    case FcitxKey_Escape:
        return SpecialKey::Escape;
    case FcitxKey_Tab:
    case FcitxKey_KP_Tab:
    case FcitxKey_ISO_Left_Tab:
        return SpecialKey::Tab;
    case FcitxKey_BackSpace:
        return SpecialKey::Backspace;
    case FcitxKey_Left:
    case FcitxKey_KP_Left:
        return SpecialKey::Left;
    case FcitxKey_Right:
    case FcitxKey_KP_Right:
        return SpecialKey::Right;
    case FcitxKey_Up:
    case FcitxKey_KP_Up:
        return SpecialKey::Up;
    case FcitxKey_Down:
    case FcitxKey_KP_Down:
        return SpecialKey::Down;
    case FcitxKey_Page_Up:
    case FcitxKey_KP_Page_Up:
        return SpecialKey::PageUp;
    case FcitxKey_Page_Down:
    case FcitxKey_KP_Page_Down:
        return SpecialKey::PageDown;
    case FcitxKey_Delete:
    case FcitxKey_KP_Delete:
        return SpecialKey::Delete;
    default:
        return SpecialKey::None;
    }
}

bool isApplicationShortcut(fcitx::KeyStates states) {
    return states.testAny(fcitx::KeyStates{
        fcitx::KeyState::Ctrl, fcitx::KeyState::Alt, fcitx::KeyState::Super,
        fcitx::KeyState::Super2, fcitx::KeyState::Hyper,
        fcitx::KeyState::Hyper2, fcitx::KeyState::Meta});
}

// Gives the engine the selection captured when the composition began, and
// reads the clipboard only if the engine asks for it: copying a large
// clipboard on every keystroke would add noticeable latency.
class ContextExternalText final : public ExternalTextSource {
public:
    ContextExternalText(XnheimeEngine *engine,
                        const fcitx::InputContext *inputContext,
                        const std::optional<std::string> &selectedText)
        : engine_(engine), inputContext_(inputContext),
          selectedText_(selectedText) {}

    bool selected_text(rust::String &text) const override {
        if (!selectedText_) {
            return false;
        }
        text = rust::String::lossy(*selectedText_);
        return true;
    }

    bool clipboard_text(rust::String &text) const override {
        try {
            const auto clipboard = engine_->clipboardText(inputContext_);
            if (!clipboard) {
                return false;
            }
            text = rust::String::lossy(*clipboard);
            return true;
        } catch (const std::exception &error) {
            FCITX_LOGC(xnheime_log, Warn)
                << "Failed to read the clipboard: " << error.what();
            return false;
        }
    }

private:
    XnheimeEngine *engine_;
    const fcitx::InputContext *inputContext_;
    const std::optional<std::string> &selectedText_;
};

} // namespace

class XnheimeCandidateWord final : public fcitx::CandidateWord {
public:
    XnheimeCandidateWord(XnheimeState *state, uint32_t index,
                         const Candidate &candidate);
    void select(fcitx::InputContext *inputContext) const override;

private:
    XnheimeState *state_;
    uint32_t index_;
    CandidateAction action_;
};

class XnheimeState final : public fcitx::InputContextProperty,
                           public CandidateNavigator {
public:
    XnheimeState(XnheimeEngine *engine, fcitx::InputContext *inputContext)
        : engine_(engine), inputContext_(inputContext),
          session_(new_session()), dictionaryMode_(engine_->dictionaryMode()) {
        applyDictionaryMode();
        syncUserDictionary();
    }

    bool composing() const { return session_->mode() != CompositionMode::Idle; }
    uint32_t candidateCount() const { return session_->candidate_count(); }

    // Returns false when the engine failed and the key should reach the
    // application unchanged.
    bool handle(const KeyAction &action) {
        switch (action.kind) {
        case KeyActionKind::PassThrough:
        case KeyActionKind::Ignore:
            return true;
        case KeyActionKind::InputText:
            return inputText(action.text);
        case KeyActionKind::DeleteBackward:
            return dispatch([&] { return session_->delete_backward(); });
        case KeyActionKind::InsertDirect:
            return dispatch([&] { return session_->insert_direct(action.text); });
        case KeyActionKind::EnterInline:
            return dispatch([&] { return session_->enter_inline(action.text); });
        case KeyActionKind::Commit:
        case KeyActionKind::CommitAndPassThrough:
            return dispatch([&] { return session_->commit(); });
        case KeyActionKind::CommitCode:
            return dispatch([&] { return session_->commit_code(); });
        case KeyActionKind::Cancel:
            return dispatch([&] { return session_->cancel(true); });
        case KeyActionKind::MoveCandidate:
            return dispatch(
                [&] { return session_->move_candidate(action.offset); });
        }
        return false;
    }

    void select(uint32_t index, CandidateAction action) {
        switch (action) {
        case CandidateAction::None:
            dispatch([&] { return session_->select_candidate(index); });
            break;
        case CandidateAction::AddUserEntry:
            inputText("+");
            break;
        default:
            FCITX_LOGC(xnheime_log, Error) << "Unknown candidate action";
            break;
        }
    }

    void moveCandidate(int offset) override {
        dispatch([&] { return session_->move_candidate(offset); });
    }

    void clear() { dispatch([&] { return session_->cancel(true); }); }

    void deactivate() {
        pendingShift_ = 0;
        repeatSuppressor_.reset();
        clear();
    }

    bool shouldIgnoreRepeat(KeyIdentity key, bool repeat,
                            bool applicationShortcut) const {
        return repeatSuppressor_.shouldIgnore(key, repeat, applicationShortcut);
    }

    void recordKeyPress(KeyIdentity key, KeyActionKind action,
                        bool wasComposing) {
        repeatSuppressor_.recordPress(key, action, wasComposing, composing());
    }

    void keyReleased(KeyIdentity key) { repeatSuppressor_.keyReleased(key); }

    void setDictionaryMode(ConfigDictionaryMode mode) {
        if (mode == dictionaryMode_) {
            return;
        }
        dictionaryMode_ = mode;
        applyDictionaryMode();
        resetComposition();
    }

    void shiftPressed(fcitx::KeySym sym, bool withOtherModifiers) {
        pendingShift_ = withOtherModifiers ? 0
                        : sym == FcitxKey_Shift_R ? 2
                                                  : 1;
    }

    bool shiftReleased(fcitx::KeySym sym) {
        const int released = sym == FcitxKey_Shift_R ? 2 : 1;
        if (std::exchange(pendingShift_, 0) != released || !composing()) {
            return false;
        }
        return dispatch([&] {
            return released == 1 ? session_->enter_inline("")
                                 : session_->commit_code();
        });
    }

    void cancelPendingShift() { pendingShift_ = 0; }

private:
    bool inputText(const std::string &text) {
        if (!composing()) {
            beginComposition();
        }
        const ContextExternalText externalText(engine_, inputContext_,
                                               selectedText_);
        return dispatch(
            [&] { return session_->input_text(text, externalText); });
    }

    void beginComposition() {
        syncUserDictionary();
        const auto &surrounding = inputContext_->surroundingText();
        if (surrounding.isValid() &&
            surrounding.anchor() != surrounding.cursor()) {
            selectedText_ = surrounding.selectedText();
        } else {
            selectedText_.reset();
        }
    }

    void syncUserDictionary() {
        engine_->refreshUserDictionary();
        const auto generation = engine_->userDictionaryGeneration();
        if (userDictionaryGeneration_ != generation) {
            session_->set_user_dictionary(engine_->userDictionary());
            userDictionaryGeneration_ = generation;
        }
    }

    void applyDictionaryMode() {
        try {
            session_->set_dictionary_mode(dictionaryMode(dictionaryMode_));
        } catch (const std::exception &error) {
            FCITX_LOGC(xnheime_log, Error) << error.what();
        }
    }

    // Runs one engine operation and applies its effects. On failure, logs it
    // and resets the composition so the input context stays usable.
    template <typename Operation>
    bool dispatch(Operation &&operation) {
        try {
            applyEffects(operation());
            return true;
        } catch (const std::exception &error) {
            FCITX_LOGC(xnheime_log, Error) << error.what();
        } catch (...) {
            FCITX_LOGC(xnheime_log, Error) << "Unknown engine failure";
        }
        session_->reset();
        resetComposition();
        return false;
    }

    void applyEffects(const rust::Vec<Effect> &effects) {
        for (const auto &effect : effects) {
            apply(effect);
        }
        if (!composing()) {
            selectedText_.reset();
        }
        updateUI();
    }

    void resetComposition() {
        preedit_.clear();
        auxiliary_.clear();
        selectedText_.reset();
        pendingShift_ = 0;
        repeatSuppressor_.reset();
        inputContext_->inputPanel().reset();
        updateUI();
    }

    void apply(const Effect &effect) {
        switch (effect.kind) {
        case EffectKind::InsertText:
            inputContext_->commitString(static_cast<std::string>(effect.text));
            preedit_.clear();
            break;
        case EffectKind::InsertPairedText:
            commitPairedText(static_cast<std::string>(effect.text),
                             static_cast<std::string>(effect.secondary_text));
            preedit_.clear();
            break;
        case EffectKind::SetMarkedText:
            preedit_ = static_cast<std::string>(effect.text);
            break;
        case EffectKind::ShowCandidates:
            showCandidates(effect);
            break;
        case EffectKind::HideCandidates:
            inputContext_->inputPanel().setCandidateList(nullptr);
            auxiliary_.clear();
            break;
        case EffectKind::DeleteBackward:
            inputContext_->forwardKey(fcitx::Key(FcitxKey_BackSpace));
            break;
        case EffectKind::ShowAddEntry:
            launchDictionaryEditor(static_cast<std::string>(effect.text));
            break;
        }
    }

    void launchDictionaryEditor(const std::string &code) {
        const auto editor = dictionaryEditorPath();
        if (!dictionaryEditorAvailable(editor)) {
            auxiliary_ = "无法启动用户词典编辑器：" + editor.string();
            return;
        }
        fcitx::startProcess({editor.string(), code});
        auxiliary_.clear();
    }

    void commitPairedText(const std::string &before,
                          const std::string &after) {
        const auto paired = makePairedText(before, after);
        if (inputContext_->capabilityFlags().test(
                fcitx::CapabilityFlag::CommitStringWithCursor)) {
            inputContext_->commitStringWithCursor(paired.text, paired.cursor);
            return;
        }

        inputContext_->commitString(paired.text);
        for (size_t index = 0; index < paired.trailingCharacters; ++index) {
            inputContext_->forwardKey(fcitx::Key(FcitxKey_Left));
        }
    }

    void showCandidates(const Effect &effect) {
        auto &panel = inputContext_->inputPanel();
        if (effect.candidates.empty()) {
            panel.setCandidateList(nullptr);
            return;
        }
        auto list = std::make_unique<PagedCandidateList>(
            this, static_cast<int>(candidate_page_size()),
            static_cast<int>(effect.page_start),
            static_cast<int>(effect.total_candidates),
            static_cast<int>(effect.selected_index));
        for (size_t index = 0; index < effect.candidates.size(); ++index) {
            list->append(std::make_unique<XnheimeCandidateWord>(
                this, effect.page_start + static_cast<uint32_t>(index),
                effect.candidates[index]));
        }
        panel.setCandidateList(std::move(list));
    }

    void updateUI() {
        auto &panel = inputContext_->inputPanel();
        if (preedit_.empty()) {
            panel.setClientPreedit(fcitx::Text());
            panel.setPreedit(fcitx::Text());
        } else if (inputContext_->capabilityFlags().test(
                       fcitx::CapabilityFlag::Preedit)) {
            // The candidate window follows the client cursor; keeping it at
            // the start stops the window from shifting with every letter.
            // The highlight already marks the whole code.
            fcitx::Text preedit(preedit_, fcitx::TextFormatFlag::HighLight);
            preedit.setCursor(0);
            panel.setClientPreedit(preedit);
            panel.setPreedit(fcitx::Text());
        } else {
            fcitx::Text preedit(preedit_);
            preedit.setCursor(static_cast<int>(preedit_.size()));
            panel.setClientPreedit(fcitx::Text());
            panel.setPreedit(preedit);
        }
        panel.setAuxDown(fcitx::Text(auxiliary_));
        inputContext_->updatePreedit();
        inputContext_->updateUserInterface(
            fcitx::UserInterfaceComponent::InputPanel);
    }

    XnheimeEngine *engine_;
    fcitx::InputContext *inputContext_;
    rust::Box<Session> session_;
    ConfigDictionaryMode dictionaryMode_;
    std::string preedit_;
    std::string auxiliary_;
    std::optional<std::string> selectedText_;
    int pendingShift_ = 0;
    RepeatSuppressor repeatSuppressor_;
    std::optional<std::uint64_t> userDictionaryGeneration_;
};

XnheimeCandidateWord::XnheimeCandidateWord(XnheimeState *state, uint32_t index,
                                           const Candidate &candidate)
    : state_(state), index_(index), action_(candidate.action) {
    setText(fcitx::Text(static_cast<std::string>(candidate.text)));
    if (!candidate.code.empty()) {
        setComment(fcitx::Text(static_cast<std::string>(candidate.code)));
    }
    if (!candidate.label.empty()) {
        setCustomLabel(fcitx::Text(static_cast<std::string>(candidate.label)));
    }
}

void XnheimeCandidateWord::select(fcitx::InputContext *inputContext) const {
    FCITX_UNUSED(inputContext);
    // Selecting replaces the candidate list, which destroys this word.
    state_->select(index_, action_);
}

XnheimeEngine::XnheimeEngine(fcitx::Instance *instance)
    : instance_(instance),
      userDictionaryDirectory_(
          static_cast<std::string>(user_dictionary_directory())),
      userDictionary_(empty_user_dictionary()),
      factory_([this](fcitx::InputContext &inputContext) {
          return new XnheimeState(this, &inputContext);
      }) {
    fcitx::readAsIni(config_, "conf/xnheime.conf");
    refreshUserDictionary();
    instance_->inputContextManager().registerProperty("xnheimeState", &factory_);
    prewarmDictionaryEditor();
}

std::optional<std::string>
XnheimeEngine::clipboardText(const fcitx::InputContext *inputContext) {
    if (auto *module = clipboard()) {
        return module->call<fcitx::IClipboard::clipboard>(inputContext);
    }
    return std::nullopt;
}

void XnheimeEngine::refreshUserDictionary() {
    if (userDictionaryDirectory_.empty()) {
        return;
    }
    const auto revision = user_dictionary_revision(userDictionaryDirectory_);
    if (userDictionaryRevision_ == revision) {
        return;
    }
    // Record the revision even when loading fails, so a broken file is not
    // reparsed on every composition until it changes again.
    userDictionaryRevision_ = revision;
    try {
        userDictionary_ = load_user_dictionary(userDictionaryDirectory_);
        ++userDictionaryGeneration_;
        FCITX_LOGC(xnheime_log, Info)
            << "Loaded " << userDictionary_->entry_count()
            << " user dictionary entries from " << userDictionaryDirectory_;
    } catch (const std::exception &error) {
        FCITX_LOGC(xnheime_log, Warn)
            << "Failed to load user dictionary from "
            << userDictionaryDirectory_ << ": " << error.what();
    }
}

void XnheimeEngine::keyEvent(const fcitx::InputMethodEntry &,
                             fcitx::KeyEvent &event) {
    auto *state = event.inputContext()->propertyFor(&factory_);
    const auto &rawKey = event.rawKey();
    const auto rawSym = rawKey.sym();
    const KeyIdentity keyId{rawKey.code(), static_cast<uint32_t>(rawSym)};
    const bool shiftKey = rawSym == FcitxKey_Shift_L || rawSym == FcitxKey_Shift_R;
    const bool shortcut = isApplicationShortcut(rawKey.states());
    if (event.isRelease()) {
        state->keyReleased(keyId);
        if (shiftKey && state->shiftReleased(rawSym)) {
            event.filterAndAccept();
        }
        return;
    }
    const bool repeat =
        rawKey.states().test(fcitx::KeyState::Repeat) ||
        event.origKey().states().test(fcitx::KeyState::Repeat);
    if (shiftKey) {
        if (repeat) {
            state->cancelPendingShift();
        } else {
            state->shiftPressed(rawSym, shortcut);
        }
        return;
    }
    state->cancelPendingShift();
    // Ctrl, Alt and the like on their own do nothing until a key follows.
    if (rawKey.isModifier()) {
        return;
    }
    if (state->shouldIgnoreRepeat(keyId, repeat, shortcut)) {
        event.filterAndAccept();
        return;
    }

    const auto key = event.key();
    const bool wasComposing = state->composing();
    KeyModifiers modifiers;
    modifiers.shift = rawKey.states().test(fcitx::KeyState::Shift);
    modifiers.capsLock = rawKey.states().test(fcitx::KeyState::CapsLock);
    modifiers.applicationShortcut = shortcut;
    modifiers.repeat = repeat;
    const auto action =
        keyAction(specialKey(key), fcitx::Key::keySymToUTF8(key.sym()),
                  modifiers, wasComposing, state->candidateCount());
    if (action.kind == KeyActionKind::PassThrough) {
        if (!repeat) {
            state->recordKeyPress(keyId, action.kind, wasComposing);
        }
        return;
    }
    if (!state->handle(action)) {
        return;
    }
    if (!repeat) {
        state->recordKeyPress(keyId, action.kind, wasComposing);
    }
    if (action.kind != KeyActionKind::CommitAndPassThrough) {
        event.filterAndAccept();
    }
}

void XnheimeEngine::reset(const fcitx::InputMethodEntry &,
                          fcitx::InputContextEvent &event) {
    event.inputContext()->propertyFor(&factory_)->clear();
}

void XnheimeEngine::deactivate(const fcitx::InputMethodEntry &,
                               fcitx::InputContextEvent &event) {
    event.inputContext()->propertyFor(&factory_)->deactivate();
}

void XnheimeEngine::reloadConfig() {
    fcitx::readAsIni(config_, "conf/xnheime.conf");
    if (!factory_.registered()) {
        return;
    }
    instance_->inputContextManager().foreach(
        [this](fcitx::InputContext *inputContext) {
            inputContext->propertyFor(&factory_)->setDictionaryMode(
                dictionaryMode());
            return true;
        });
}

void XnheimeEngine::setConfig(const fcitx::RawConfig &config) {
    config_.load(config, true);
    fcitx::safeSaveAsIni(config_, "conf/xnheime.conf");
    reloadConfig();
}

fcitx::AddonInstance *XnheimeEngineFactory::create(fcitx::AddonManager *manager) {
    return new XnheimeEngine(manager->instance());
}

} // namespace xnheime

FCITX_ADDON_FACTORY_V2(xnheime, xnheime::XnheimeEngineFactory);
