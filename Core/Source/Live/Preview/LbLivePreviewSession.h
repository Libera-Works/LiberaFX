#pragma once

// One live preview (#574 step 7), behind liberafx/LivePreview.h. The engine's thread owns everything but Socket.
#include "LbPreviewDiscovery.h"
#include "LbPreviewMessages.h"

#include "liberafx/engine/Live/LbLivePreview.h"

#include <deque>
#include <mutex>
#include <string>
#include <vector>

namespace liberafx::livepreview {

class LivePreviewSession final {
public:
    LivePreviewSession(const LiberaLivePreviewSettings& settings, const LiberaLivePreviewEngine& engine);
    ~LivePreviewSession();
    LivePreviewSession(const LivePreviewSession&) = delete;
    LivePreviewSession& operator=(const LivePreviewSession&) = delete;

    void discover(const std::string& testPipe);
    [[nodiscard]] auto candidate(std::uint32_t index) const noexcept -> const PreviewCandidate*;
    [[nodiscard]] auto select(const std::string& pipeName) -> bool;
    [[nodiscard]] auto connectInvitation(const std::string& invitation, const std::string& certificatePem) -> bool;
    void disconnect();
    void tick(double seconds);
    [[nodiscard]] auto status() const noexcept -> LiberaLivePreviewStatus;
    [[nodiscard]] auto send(const std::string& text) -> bool;
    void requestPackage();
    void effectStopped();
    [[nodiscard]] auto inTick() const noexcept -> bool { return inTick_; }

    // From any thread.
    [[nodiscard]] auto checkCertificate(std::uint64_t socket, const std::uint8_t* certificate, std::size_t size, std::string& token)
        -> LiberaResult;
    [[nodiscard]] auto socketOpened(std::uint64_t socket) -> LiberaResult;
    [[nodiscard]] auto socketReceived(std::uint64_t socket, const std::uint8_t* bytes, std::size_t size, bool isText) -> LiberaResult;
    [[nodiscard]] auto socketClosed(std::uint64_t socket) -> LiberaResult;

private:
    /// What the threads of the engine's socket tell the engine's thread. Guarded by mutex.
    struct Socket final {
        std::uint64_t id = 0; // 0: none
        host::PreviewConnectionInvitation connection;
        bool certificateChecked = false, wrongCertificate = false, opened = false, closed = false, badMessage = false;
        std::deque<std::vector<std::uint8_t>> messages;
        std::size_t messageBytes = 0;
        // What is longer than one message comes in pieces: what came of it so far, and its whole size.
        std::vector<std::uint8_t> unfinished;
        std::size_t unfinishedSize = 0;
    };

    void connect();
    void closeSocket();
    void end(std::uint32_t problem);
    void lost();
    void askAgain();
    void opened();
    void tickSearch();
    void tickSocket(double seconds);
    void tickWait(double seconds);
    void receive();
    /// False: the editor broke the rules.
    [[nodiscard]] auto handle(const std::vector<std::uint8_t>& message) -> bool;
    [[nodiscard]] auto handleControl(const FrameView& frame) -> bool;
    void handleSignals(const PreviewControl& control);
    void handleRequest(const FrameView& frame, const PreviewRequest& request);
    void handleParameters(const FrameView& frame);
    void handleProgram(const FrameView& frame);
    void handlePlayback(const FrameView& frame);
    void wantPackage();
    void sendValues(double seconds);
    void sendStatistics(std::uint64_t programSequence, bool stopped);
    [[nodiscard]] auto current(std::uint64_t socket) const noexcept -> bool { return socketId_ == socket; }

    // The settings, with texts of our own.
    std::string hello_, path_;
    std::uint32_t flags_ = 0;
    LiberaLivePreviewEngine engine_{};

    std::uint32_t state_ = LIBERA_LIVE_PREVIEW_DISCONNECTED;
    std::uint32_t problem_ = LIBERA_LIVE_PREVIEW_NO_PROBLEM;
    bool inTick_ = false;
    PreviewDiscovery discovery_;
    std::string testPipe_;
    std::vector<PreviewCandidate> candidates_;
    PreviewCandidate target_; // pipeName empty: the user pasted it
    std::uint64_t socketId_ = 0, lastSocketId_ = 0;
    double wait_ = 0;         // until the next attempt, or how long this one lasts
    std::uint32_t attempt_ = 0;
    bool wasConnected_ = false; // to this target; only then is it tried again
    bool asking_ = false;       // the editor's pipe, before an attempt
    bool sendFailed_ = false;
    double reopen_ = -1;        // the editor asked for a new connection

    SequenceCursor cursor_;
    std::uint64_t program_ = 0, message_ = 0;
    bool awaitingPackage_ = false, rejectedPackage_ = false;
    std::int64_t signalSequence_ = -1;
    std::vector<PreviewNodeId> watched_;
    std::vector<LiberaLivePreviewValue> values_;
    std::uint64_t valuesProgram_ = 0;
    double valuesTime_ = 0, valuesWait_ = 0;
    bool valuesSent_ = false;
    double statisticsWait_ = 0;
    std::string lastStatistics_;

    mutable std::mutex mutex_;
    Socket socket_;
};

} // namespace liberafx::livepreview
