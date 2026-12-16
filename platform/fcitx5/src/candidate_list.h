#ifndef FCITX5_XNHEIME_CANDIDATE_LIST_H
#define FCITX5_XNHEIME_CANDIDATE_LIST_H

#include <fcitx/candidatelist.h>
#include <fcitx/text.h>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace xnheime {

// Receives the navigation that the panel performs on its own, such as the page
// buttons and the scroll wheel, so the engine stays the only owner of the
// selection. Implementations usually replace the candidate list, destroying
// the list that called them.
class CandidateNavigator {
public:
    virtual ~CandidateNavigator() = default;
    virtual void moveCandidate(int offset) = 0;
};

// Holds one page of candidates. Paging and cursor movement are forwarded to
// the navigator instead of being tracked here, unlike CommonCandidateList.
class PagedCandidateList final : public fcitx::CandidateList,
                                 public fcitx::PageableCandidateList,
                                 public fcitx::CursorMovableCandidateList {
public:
    PagedCandidateList(CandidateNavigator *navigator, int pageSize,
                       int pageStart, int totalCandidates, int selectedIndex)
        : navigator_(navigator), pageSize_(pageSize), pageStart_(pageStart),
          totalCandidates_(totalCandidates), selectedIndex_(selectedIndex) {
        setPageable(this);
        setCursorMovable(this);
    }

    void append(std::unique_ptr<fcitx::CandidateWord> word) {
        labels_.emplace_back(std::to_string(labels_.size() + 1) + ". ");
        words_.push_back(std::move(word));
    }

    const fcitx::Text &label(int index) const override {
        return labels_.at(index);
    }
    const fcitx::CandidateWord &candidate(int index) const override {
        return *words_.at(index);
    }
    int size() const override { return static_cast<int>(words_.size()); }
    int cursorIndex() const override {
        const int index = selectedIndex_ - pageStart_;
        return index >= 0 && index < size() ? index : -1;
    }
    fcitx::CandidateLayoutHint layoutHint() const override {
        return fcitx::CandidateLayoutHint::NotSet;
    }

    bool hasPrev() const override { return pageStart_ > 0; }
    bool hasNext() const override {
        return pageStart_ + size() < totalCandidates_;
    }
    // Each call below may destroy this list: return right after it.
    void prev() override {
        if (hasPrev()) {
            navigator_->moveCandidate(-pageSize_);
        }
    }
    void next() override {
        if (hasNext()) {
            navigator_->moveCandidate(pageSize_);
        }
    }
    bool usedNextBefore() const override { return false; }
    int totalPages() const override {
        return (totalCandidates_ + pageSize_ - 1) / pageSize_;
    }
    int currentPage() const override { return pageStart_ / pageSize_; }

    void prevCandidate() override { navigator_->moveCandidate(-1); }
    void nextCandidate() override { navigator_->moveCandidate(1); }

private:
    CandidateNavigator *navigator_;
    int pageSize_;
    int pageStart_;
    int totalCandidates_;
    int selectedIndex_;
    std::vector<fcitx::Text> labels_;
    std::vector<std::unique_ptr<fcitx::CandidateWord>> words_;
};

} // namespace xnheime

#endif
