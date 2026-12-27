#pragma once

// Finds the LIBERA FX editors that run on this PC (#574 step 7). It has no thread (docs/design/thread-provider.md) and never
// waits: poll, called once a frame, looks what has come. Windows only: the other systems answer Unsupported at once, and the
// user pastes the connection instead.
#include "LbPreviewTrust.h"

#include <memory>
#include <string>
#include <vector>

namespace liberafx::livepreview {

struct PreviewCandidate final {
    std::string pipeName;
    std::string invitation; // the JSON text, for an engine that keeps it
    host::PreviewConnectionInvitation connection;
    std::string certificatePem; // only when it was asked for; its fingerprint is the one of the invitation
};

/// The engine words these for its user: each has its own name for "Paste Connection".
enum class PreviewDiscoveryOutcome { Found, NoEditor, TooManyPipes, TooManyEditors, InvalidTestPipe, Unsupported };

struct PreviewDiscoveryResult final {
    PreviewDiscoveryOutcome outcome = PreviewDiscoveryOutcome::NoEditor;
    std::vector<PreviewCandidate> candidates;
};

struct PreviewDiscoveryRequest final {
    std::string testPipe; // asks only this pipe, which need not be served by LiberaFx.exe
    std::string onlyPipe; // asks only this editor, with every check; empty: all of them
    /// For an engine that cannot look at the certificate of its connection. An editor that has none to give is left out.
    bool withCertificate = false;
};

class PreviewDiscovery final {
public:
    PreviewDiscovery();
    ~PreviewDiscovery(); // cancels
    PreviewDiscovery(const PreviewDiscovery&) = delete;
    PreviewDiscovery& operator=(const PreviewDiscovery&) = delete;

    /// Cancels a search that runs, then starts this one.
    void begin(const PreviewDiscoveryRequest& request = {});
    /// Ends the search at once, also in the middle of a question.
    void cancel();
    [[nodiscard]] auto running() const noexcept -> bool;
    /// Goes on with the search. True once for each, when it is over.
    [[nodiscard]] auto poll(PreviewDiscoveryResult& result) -> bool;

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace liberafx::livepreview
