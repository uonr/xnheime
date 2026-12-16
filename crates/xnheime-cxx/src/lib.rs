use std::any::Any;
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::sync::Arc;
use xnheime_core::{
    CandidateItem as CoreCandidate, CompositionEffect as CoreEffect, CompositionEvent as CoreEvent,
    CompositionMode as CoreMode, CompositionSession as CoreSession,
    DictionaryMode as CoreDictionaryMode, ExternalTextSource as CoreExternalTextSource,
    UserDictionary as CoreUserDictionary, CANDIDATES_PER_ROW,
};

#[cxx::bridge(namespace = "xnheime")]
mod ffi {
    #[derive(Clone, Copy, Debug, Eq, PartialEq)]
    enum DictionaryMode {
        Expert,
        Regular,
        Beginner,
    }

    #[derive(Clone, Copy, Debug, Eq, PartialEq)]
    enum CompositionMode {
        Idle,
        Converting,
        Inline,
    }

    #[derive(Clone, Copy, Debug, Eq, PartialEq)]
    enum EffectKind {
        InsertText,
        InsertPairedText,
        SetMarkedText,
        ShowCandidates,
        HideCandidates,
        DeleteBackward,
        ShowAddEntry,
    }

    #[derive(Clone, Copy, Debug, Eq, PartialEq)]
    enum CandidateKind {
        Text,
        Action,
    }

    #[derive(Clone, Copy, Debug, Eq, PartialEq)]
    enum CandidateAction {
        None,
        AddUserEntry,
    }

    struct Candidate {
        kind: CandidateKind,
        text: String,
        code: String,
        label: String,
        action: CandidateAction,
    }

    /// One page of candidates: the row holding the selected candidate.
    struct Effect {
        kind: EffectKind,
        text: String,
        secondary_text: String,
        /// Candidates of the current page only.
        candidates: Vec<Candidate>,
        /// Global index of `candidates[0]`.
        page_start: u32,
        /// Number of candidates across all pages.
        total_candidates: u32,
        /// Global index of the selected candidate.
        selected_index: u32,
    }

    struct DispatchResult {
        effects: Vec<Effect>,
        mode: CompositionMode,
        candidate_count: u32,
    }

    unsafe extern "C++" {
        include!("xnheime-cxx/include/external_text.h");

        type ExternalTextSource;

        fn selected_text(self: &ExternalTextSource, text: &mut String) -> bool;
        fn clipboard_text(self: &ExternalTextSource, text: &mut String) -> bool;
    }

    // Every fallible function catches Rust panics and reports them as
    // exceptions: an unwinding panic would otherwise abort the host process,
    // which for fcitx5 is the whole input method daemon.
    extern "Rust" {
        type Session;
        type SharedUserDictionary;

        /// Candidates per page in ShowCandidates effects.
        fn candidate_page_size() -> u32;

        fn empty_user_dictionary() -> Box<SharedUserDictionary>;
        fn load_user_dictionary(directory: &str) -> Result<Box<SharedUserDictionary>>;
        fn entry_count(self: &SharedUserDictionary) -> u32;

        fn new_session() -> Box<Session>;
        fn set_dictionary_mode(self: &mut Session, mode: DictionaryMode) -> Result<()>;
        fn set_user_dictionary(self: &mut Session, dictionary: &SharedUserDictionary);
        fn input_text(
            self: &mut Session,
            text: &str,
            external_text: &ExternalTextSource,
        ) -> Result<DispatchResult>;
        fn insert_direct(self: &mut Session, text: &str) -> Result<DispatchResult>;
        fn enter_inline(self: &mut Session, text: &str) -> Result<DispatchResult>;
        fn commit(self: &mut Session) -> Result<DispatchResult>;
        fn commit_code(self: &mut Session) -> Result<DispatchResult>;
        fn cancel(self: &mut Session, clear_marked_text: bool) -> Result<DispatchResult>;
        fn move_candidate(self: &mut Session, offset: i32) -> Result<DispatchResult>;
        fn select_candidate(self: &mut Session, index: u32) -> Result<DispatchResult>;
        /// Resets the composition without producing effects, for recovery.
        fn reset(self: &mut Session);
    }
}

fn panic_message(payload: Box<dyn Any + Send>) -> String {
    let detail = payload
        .downcast_ref::<&str>()
        .copied()
        .or_else(|| payload.downcast_ref::<String>().map(String::as_str))
        .unwrap_or("unknown panic");
    format!("xnheime engine panicked: {detail}")
}

fn guard<T>(operation: impl FnOnce() -> T) -> Result<T, String> {
    catch_unwind(AssertUnwindSafe(operation)).map_err(panic_message)
}

fn candidate_page_size() -> u32 {
    CANDIDATES_PER_ROW as u32
}

pub struct SharedUserDictionary(Arc<CoreUserDictionary>);

fn empty_user_dictionary() -> Box<SharedUserDictionary> {
    Box::new(SharedUserDictionary(Arc::default()))
}

fn load_user_dictionary(directory: &str) -> Result<Box<SharedUserDictionary>, String> {
    guard(|| CoreUserDictionary::load_directory(std::path::Path::new(directory)))?
        .map(|(dictionary, _)| Box::new(SharedUserDictionary(Arc::new(dictionary))))
        .map_err(|error| error.to_string())
}

impl SharedUserDictionary {
    fn entry_count(&self) -> u32 {
        self.0.entry_count() as u32
    }
}

struct CxxExternalText<'a>(&'a ffi::ExternalTextSource);

impl CoreExternalTextSource for CxxExternalText<'_> {
    fn selected_text(&self) -> Option<String> {
        let mut text = String::new();
        self.0.selected_text(&mut text).then_some(text)
    }

    fn clipboard_text(&self) -> Option<String> {
        let mut text = String::new();
        self.0.clipboard_text(&mut text).then_some(text)
    }
}

pub struct Session(CoreSession);

fn new_session() -> Box<Session> {
    Box::new(Session(CoreSession::new()))
}

impl Session {
    fn set_dictionary_mode(&mut self, mode: ffi::DictionaryMode) -> Result<(), String> {
        let mode = match mode {
            ffi::DictionaryMode::Expert => CoreDictionaryMode::Expert,
            ffi::DictionaryMode::Regular => CoreDictionaryMode::Regular,
            ffi::DictionaryMode::Beginner => CoreDictionaryMode::Beginner,
            _ => return Err("unknown dictionary mode".into()),
        };
        self.0.set_dictionary_mode(mode);
        Ok(())
    }

    fn set_user_dictionary(&mut self, dictionary: &SharedUserDictionary) {
        self.0.set_shared_user_dictionary(Arc::clone(&dictionary.0));
    }

    fn input_text(
        &mut self,
        text: &str,
        external_text: &ffi::ExternalTextSource,
    ) -> Result<ffi::DispatchResult, String> {
        guard(|| {
            let effects = self.0.dispatch_with_external_text_source(
                CoreEvent::InputText { text: text.into() },
                &CxxExternalText(external_text),
            );
            self.finish_dispatch(effects)
        })
        .inspect_err(|_| self.reset())
    }

    fn insert_direct(&mut self, text: &str) -> Result<ffi::DispatchResult, String> {
        self.dispatch(CoreEvent::InsertDirect { text: text.into() })
    }

    fn enter_inline(&mut self, text: &str) -> Result<ffi::DispatchResult, String> {
        self.dispatch(CoreEvent::EnterInline { text: text.into() })
    }

    fn commit(&mut self) -> Result<ffi::DispatchResult, String> {
        self.dispatch(CoreEvent::Commit)
    }

    fn commit_code(&mut self) -> Result<ffi::DispatchResult, String> {
        self.dispatch(CoreEvent::CommitCode)
    }

    fn cancel(&mut self, clear_marked_text: bool) -> Result<ffi::DispatchResult, String> {
        self.dispatch(CoreEvent::Cancel { clear_marked_text })
    }

    fn move_candidate(&mut self, offset: i32) -> Result<ffi::DispatchResult, String> {
        self.dispatch(CoreEvent::MoveCandidate { offset })
    }

    fn select_candidate(&mut self, index: u32) -> Result<ffi::DispatchResult, String> {
        self.dispatch(CoreEvent::SelectCandidate { index })
    }

    fn reset(&mut self) {
        // Cancel only changes the mode, so it cannot panic itself.
        let _ = guard(|| self.0.dispatch(CoreEvent::Cancel { clear_marked_text: true }));
    }

    fn dispatch(&mut self, event: CoreEvent) -> Result<ffi::DispatchResult, String> {
        guard(|| {
            let effects = self.0.dispatch(event);
            self.finish_dispatch(effects)
        })
        .inspect_err(|_| self.reset())
    }

    fn finish_dispatch(&self, effects: Vec<CoreEffect>) -> ffi::DispatchResult {
        let mode = self.0.mode();
        ffi::DispatchResult {
            effects: effects.into_iter().map(Into::into).collect(),
            mode: match mode {
                CoreMode::Idle => ffi::CompositionMode::Idle,
                CoreMode::Converting { .. } => ffi::CompositionMode::Converting,
                CoreMode::Inline => ffi::CompositionMode::Inline,
            },
            candidate_count: match mode {
                CoreMode::Converting { candidate_count } => candidate_count,
                CoreMode::Idle | CoreMode::Inline => 0,
            },
        }
    }
}

impl From<&CoreCandidate> for ffi::Candidate {
    fn from(candidate: &CoreCandidate) -> Self {
        match candidate {
            CoreCandidate::Candidate { text, code } => Self {
                kind: ffi::CandidateKind::Text,
                text: text.as_str().into(),
                code: code.as_deref().unwrap_or_default().into(),
                label: String::new(),
                action: ffi::CandidateAction::None,
            },
            CoreCandidate::ActionHint {
                text,
                label,
                action: xnheime_core::CandidateAction::AddUserEntry,
            } => Self {
                kind: ffi::CandidateKind::Action,
                text: text.as_str().into(),
                code: String::new(),
                label: label.as_str().into(),
                action: ffi::CandidateAction::AddUserEntry,
            },
        }
    }
}

impl From<CoreEffect> for ffi::Effect {
    fn from(effect: CoreEffect) -> Self {
        let mut result = Self {
            kind: ffi::EffectKind::HideCandidates,
            text: String::new(),
            secondary_text: String::new(),
            candidates: Vec::new(),
            page_start: 0,
            total_candidates: 0,
            selected_index: 0,
        };
        match effect {
            CoreEffect::InsertText { text } => {
                result.kind = ffi::EffectKind::InsertText;
                result.text = text.into();
            }
            CoreEffect::InsertPairedText { before, after } => {
                result.kind = ffi::EffectKind::InsertPairedText;
                result.text = before.into();
                result.secondary_text = after.into();
            }
            CoreEffect::SetMarkedText { text } => {
                result.kind = ffi::EffectKind::SetMarkedText;
                result.text = text.into();
            }
            CoreEffect::ShowCandidates {
                candidates,
                selected_index,
                ..
            } => {
                let total = candidates.len();
                let selected = (selected_index as usize).min(total.saturating_sub(1));
                let page_start = selected / CANDIDATES_PER_ROW * CANDIDATES_PER_ROW;
                let page_end = (page_start + CANDIDATES_PER_ROW).min(total);
                result.kind = ffi::EffectKind::ShowCandidates;
                result.candidates = candidates[page_start..page_end]
                    .iter()
                    .map(Into::into)
                    .collect();
                result.page_start = page_start as u32;
                result.total_candidates = total as u32;
                result.selected_index = selected as u32;
            }
            CoreEffect::HideCandidates => {}
            CoreEffect::DeleteBackward => result.kind = ffi::EffectKind::DeleteBackward,
            CoreEffect::ShowAddEntryDialog { code } => {
                result.kind = ffi::EffectKind::ShowAddEntry;
                result.text = code.into();
            }
        }
        result
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn dispatch_returns_only_the_selected_page() {
        let mut session = new_session();
        session.dispatch(CoreEvent::InputText { text: "n".into() }).unwrap();
        let result = session.dispatch(CoreEvent::InputText { text: "`".into() }).unwrap();
        assert_eq!(result.mode, ffi::CompositionMode::Converting);
        let show = result
            .effects
            .iter()
            .find(|effect| effect.kind == ffi::EffectKind::ShowCandidates)
            .unwrap();
        assert_eq!(show.kind, ffi::EffectKind::ShowCandidates);
        assert!(show.total_candidates as usize > CANDIDATES_PER_ROW);
        assert_eq!(show.candidates.len(), CANDIDATES_PER_ROW);
        assert_eq!(show.page_start, 0);

        let result = session.move_candidate(CANDIDATES_PER_ROW as i32).unwrap();
        let show = result
            .effects
            .iter()
            .find(|effect| effect.kind == ffi::EffectKind::ShowCandidates)
            .unwrap();
        assert_eq!(show.page_start as usize, CANDIDATES_PER_ROW);
        assert_eq!(show.selected_index as usize, CANDIDATES_PER_ROW);
        assert!(!show.candidates.is_empty());
    }

    #[test]
    fn panics_become_errors() {
        let error = guard(|| -> u32 { panic!("boom") }).unwrap_err();
        assert!(error.contains("boom"));
    }
}
