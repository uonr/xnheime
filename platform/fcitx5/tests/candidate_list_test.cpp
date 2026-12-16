#include "candidate_list.h"

#include <fcitx/inputcontext.h>
#include <fcitx/text.h>
#include <memory>
#include <string>
#include <vector>

namespace {

class Candidate final : public fcitx::CandidateWord {
public:
    explicit Candidate(int index)
        : fcitx::CandidateWord(fcitx::Text(std::to_string(index))) {}

    void select(fcitx::InputContext *) const override {}
};

class RecordingNavigator final : public xnheime::CandidateNavigator {
public:
    void moveCandidate(int offset) override { offsets.push_back(offset); }

    std::vector<int> offsets;
};

std::unique_ptr<xnheime::PagedCandidateList>
makePage(RecordingNavigator &navigator, int pageStart, int count, int total,
         int selected) {
    auto list = std::make_unique<xnheime::PagedCandidateList>(
        &navigator, 9, pageStart, total, selected);
    for (int index = 0; index < count; ++index) {
        list->append(std::make_unique<Candidate>(pageStart + index));
    }
    return list;
}

} // namespace

int main() {
    RecordingNavigator navigator;

    {
        const auto firstPage = makePage(navigator, 0, 9, 12, 2);
        auto &first = *firstPage;
        if (first.size() != 9 || first.cursorIndex() != 2 ||
            first.label(0).toString() != "1. " ||
            first.label(8).toString() != "9. ") {
            return 1;
        }
        if (first.hasPrev() || !first.hasNext() || first.totalPages() != 2 ||
            first.currentPage() != 0) {
            return 2;
        }
        // The list never pages by itself: it asks the engine to move.
        first.prev();
        first.next();
        first.toCursorMovable()->nextCandidate();
        first.toPageable()->prev();
        if (navigator.offsets != std::vector<int>{9, 1}) {
            return 3;
        }
        if (first.cursorIndex() != 2) {
            return 4;
        }
    }

    {
        navigator.offsets.clear();
        const auto lastPage = makePage(navigator, 9, 3, 12, 11);
        auto &last = *lastPage;
        if (last.cursorIndex() != 2 || !last.hasPrev() || last.hasNext() ||
            last.currentPage() != 1) {
            return 5;
        }
        last.prev();
        last.next();
        last.prevCandidate();
        if (navigator.offsets != std::vector<int>{-9, -1}) {
            return 6;
        }
    }

    return 0;
}
