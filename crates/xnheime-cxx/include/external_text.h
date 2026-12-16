#ifndef XNHEIME_CXX_EXTERNAL_TEXT_H
#define XNHEIME_CXX_EXTERNAL_TEXT_H

#include "rust/cxx.h"

namespace xnheime {

// Text outside the composition, such as the selection and the clipboard. The
// engine asks for it only when a translator needs it, so implementations may
// read it lazily. Implementations must not throw: an exception thrown into
// Rust terminates the process.
class ExternalTextSource {
public:
    virtual ~ExternalTextSource() = default;

    // Stores the text in `text` and returns true when it is available.
    virtual bool selected_text(rust::String &text) const = 0;
    virtual bool clipboard_text(rust::String &text) const = 0;
};

} // namespace xnheime

#endif
