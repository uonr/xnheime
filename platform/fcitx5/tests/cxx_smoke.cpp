#include "xnheime-cxx/src/lib.rs.h"
#include <exception>

namespace {

class StaticExternalText final : public xnheime::ExternalTextSource {
public:
    bool selected_text(rust::String &) const override { return false; }

    bool clipboard_text(rust::String &text) const override {
        ++clipboardReads;
        text = "好";
        return true;
    }

    mutable int clipboardReads = 0;
};

const xnheime::Effect *findCandidates(const xnheime::DispatchResult &result) {
    for (const auto &effect : result.effects) {
        if (effect.kind == xnheime::EffectKind::ShowCandidates) {
            return &effect;
        }
    }
    return nullptr;
}

} // namespace

int main() {
    StaticExternalText externalText;
    auto session = xnheime::new_session();
    auto result = session->input_text("n", externalText);
    const auto *show = findCandidates(result);
    if (result.mode != xnheime::CompositionMode::Converting || !show ||
        show->candidates.empty() || show->candidates[0].text.empty() ||
        show->candidates.size() > xnheime::candidate_page_size()) {
        return 1;
    }

    session->cancel(false);
    for (const char *input : {"g", "i", "t"}) {
        result = session->input_text(input, externalText);
    }
    show = findCandidates(result);
    if (!show || show->candidates.empty()) {
        return 2;
    }
    const auto &actionCandidate = show->candidates[0];
    if (actionCandidate.kind != xnheime::CandidateKind::Action ||
        actionCandidate.action != xnheime::CandidateAction::AddUserEntry ||
        actionCandidate.label != "+") {
        return 3;
    }

    // The clipboard is read only by reverse lookup.
    session->cancel(true);
    for (const char *input : {"n", "i", " ", "o", "f"}) {
        session->input_text(input, externalText);
    }
    if (externalText.clipboardReads != 0) {
        return 4;
    }
    result = session->input_text("i", externalText);
    show = findCandidates(result);
    if (externalText.clipboardReads != 1 || !show || show->candidates.empty() ||
        show->candidates[0].text != "好") {
        return 5;
    }

    bool failedAsExpected = false;
    try {
        xnheime::load_user_dictionary("/dev/null");
    } catch (const std::exception &) {
        failedAsExpected = true;
    }
    if (!failedAsExpected) {
        return 6;
    }

    auto dictionary = xnheime::empty_user_dictionary();
    session->set_user_dictionary(*dictionary);
    return dictionary->entry_count() == 0 ? 0 : 7;
}
