#include "LbLivePreviewSession.h"

#include "liberafx/engine/Live/LbPackagePreviewContract.h"

#include <algorithm>
#include <cstring>
#include <utility>

namespace liberafx::livepreview {
namespace live_preview_session_detail {

constexpr double kConnectSeconds = 10;
constexpr double kReopenSeconds = 0.1;     // the answer goes out first
constexpr double kValuesSeconds = 0.25;
constexpr double kStatisticsSeconds = 1;
constexpr int kMessagesInTick = 8;
constexpr std::size_t kQueuedMessages = 64;
constexpr std::size_t kMaximumMessage = LIBERA_LIVE_PREVIEW_MAXIMUM_MESSAGE;
constexpr std::size_t kMaximumFrame = kLbHeaderBytes + kLbMaxProgramBytes;
constexpr double kPauses[] = {1, 2, 4, 8, 16}; // before each attempt to connect again; after the last one it is over
constexpr auto kAttempts = static_cast<std::uint32_t>(sizeof(kPauses) / sizeof(kPauses[0]));

/// Core checks a parameter delta before the engine sees it.
class DeltaAdapter final : public host::IPackagePreviewAdapter {
public:
    DeltaAdapter(const LiberaLivePreviewEngine& engine, const FrameView& frame) noexcept : engine_(engine), frame_(frame) {}
    auto loadPackage(const std::uint8_t*, std::size_t, bool, double) -> Result override { return Result::UnsupportedBinary; }
    auto setPlayback(bool, double) -> Result override { return Result::UnsupportedBinary; }
    auto supportsCurveDeltas() const noexcept -> bool override { return true; }
    auto applyParameterDelta(const host::ParameterDeltaUpdate*, std::size_t) -> Result override
    {
        return engine_.applyParameters(engine_.user, reinterpret_cast<const char*>(frame_.payload), frame_.payloadLength) == LIBERA_OK
            ? Result::Ok : Result::NotReady;
    }
    void resetPreview() override {}
    auto hasBuiltinSpriteMaterials() const -> bool override { return true; }

private:
    const LiberaLivePreviewEngine& engine_;
    const FrameView& frame_;
};

auto textOf(const FrameView& frame) noexcept -> std::string_view
{
    return {reinterpret_cast<const char*>(frame.payload), frame.payloadLength};
}

} // namespace live_preview_session_detail
using namespace live_preview_session_detail;

LivePreviewSession::LivePreviewSession(const LiberaLivePreviewSettings& settings, const LiberaLivePreviewEngine& engine)
    : hello_(previewHello(settings)),
      path_("/preview?protocol=3" + (settings.previewCapability ? "&" + std::string{settings.previewCapability} + "=1" : std::string{})),
      flags_(settings.flags), engine_(engine)
{
}

LivePreviewSession::~LivePreviewSession() { disconnect(); }

// ---- Finding and connecting ----

void LivePreviewSession::discover(const std::string& testPipe)
{
    end(LIBERA_LIVE_PREVIEW_NO_PROBLEM);
    testPipe_ = testPipe;
    state_ = LIBERA_LIVE_PREVIEW_SEARCHING;
    discovery_.begin({testPipe_, "", (flags_ & LIBERA_LIVE_PREVIEW_NEEDS_CERTIFICATE) != 0});
}

void LivePreviewSession::tickSearch()
{
    auto result = PreviewDiscoveryResult{};
    if (!discovery_.poll(result)) return;
    switch (result.outcome)
    {
    case PreviewDiscoveryOutcome::Found: break;
    case PreviewDiscoveryOutcome::NoEditor: return end(LIBERA_LIVE_PREVIEW_NO_EDITOR);
    case PreviewDiscoveryOutcome::TooManyPipes:
    case PreviewDiscoveryOutcome::TooManyEditors: return end(LIBERA_LIVE_PREVIEW_TOO_MANY_EDITORS);
    case PreviewDiscoveryOutcome::InvalidTestPipe: return end(LIBERA_LIVE_PREVIEW_BAD_TEST_PIPE);
    case PreviewDiscoveryOutcome::Unsupported: return end(LIBERA_LIVE_PREVIEW_NO_DISCOVERY);
    }
    candidates_ = std::move(result.candidates);
    if (candidates_.size() == 1) static_cast<void>(select(std::string{candidates_[0].pipeName}));
    else state_ = LIBERA_LIVE_PREVIEW_CHOOSE;
}

auto LivePreviewSession::candidate(std::uint32_t index) const noexcept -> const PreviewCandidate*
{
    return index < candidates_.size() ? &candidates_[index] : nullptr;
}

auto LivePreviewSession::select(const std::string& pipeName) -> bool
{
    const auto found = std::find_if(candidates_.begin(), candidates_.end(),
        [&](const auto& candidate) { return candidate.pipeName == pipeName; });
    if (found == candidates_.end()) return false;
    target_ = std::move(*found);
    candidates_.clear();
    connect();
    return true;
}

auto LivePreviewSession::connectInvitation(const std::string& invitation, const std::string& certificatePem) -> bool
{
    auto target = PreviewCandidate{};
    auto error = std::string{};
    const auto refuse = [this](std::uint32_t problem) { problem_ = problem; return false; };
    if (!host::parsePreviewConnectionInvitation(invitation.data(), invitation.size(), target.connection, error))
        return refuse(LIBERA_LIVE_PREVIEW_BAD_INVITATION);
    const auto& host = target.connection.host;
    if ((flags_ & LIBERA_LIVE_PREVIEW_THIS_COMPUTER_ONLY) && host != "127.0.0.1" && host != "localhost")
        return refuse(LIBERA_LIVE_PREVIEW_OTHER_COMPUTER);
    if (flags_ & LIBERA_LIVE_PREVIEW_NEEDS_CERTIFICATE)
    {
        auto der = std::vector<std::uint8_t>{};
        if (!readPreviewCertificate(certificatePem, der) ||
            !isInvitedCertificate(der.data(), der.size(), target.connection.certificateFingerprint))
            return refuse(LIBERA_LIVE_PREVIEW_WRONG_CERTIFICATE);
        target.certificatePem = certificatePem;
    }
    end(LIBERA_LIVE_PREVIEW_NO_PROBLEM);
    target_ = std::move(target);
    connect();
    return true;
}

void LivePreviewSession::connect()
{
    closeSocket();
    const auto id = ++lastSocketId_;
    {
        const auto lock = std::lock_guard{mutex_};
        socket_ = Socket{};
        socket_.id = id;
        socket_.connection = target_.connection;
    }
    socketId_ = id;
    state_ = LIBERA_LIVE_PREVIEW_CONNECTING;
    wait_ = 0;
    // The editor listens on IPv4, and "localhost" may mean IPv6 first.
    const auto& host = target_.connection.host == "localhost" ? std::string{"127.0.0.1"} : target_.connection.host;
    const auto result = engine_.open(engine_.user, id, host.c_str(), static_cast<std::uint32_t>(target_.connection.port),
        path_.c_str(), target_.certificatePem.empty() ? nullptr : target_.certificatePem.c_str());
    if (result == LIBERA_OK || !current(id)) return;
    lost();
}

void LivePreviewSession::closeSocket()
{
    if (socketId_ == 0) return;
    const auto id = std::exchange(socketId_, 0);
    {
        const auto lock = std::lock_guard{mutex_};
        socket_ = Socket{};
    }
    sendFailed_ = false;
    reopen_ = -1;
    engine_.close(engine_.user, id);
}

void LivePreviewSession::end(std::uint32_t problem)
{
    discovery_.cancel();
    candidates_.clear();
    target_ = {};
    attempt_ = 0;
    asking_ = false;
    state_ = LIBERA_LIVE_PREVIEW_DISCONNECTED;
    problem_ = problem;
    program_ = message_ = 0;
    const auto shown = std::exchange(wasConnected_, false);
    closeSocket();
    if (shown) engine_.ended(engine_.user);
}

void LivePreviewSession::disconnect() { end(LIBERA_LIVE_PREVIEW_NO_PROBLEM); }

/// The connection broke, or an attempt failed. Only an editor that was connected once is tried again.
void LivePreviewSession::lost()
{
    if (!wasConnected_) return end(LIBERA_LIVE_PREVIEW_COULD_NOT_CONNECT);
    if (attempt_ == kAttempts) return end(LIBERA_LIVE_PREVIEW_CONNECTION_LOST);
    closeSocket();
    problem_ = LIBERA_LIVE_PREVIEW_CONNECTION_LOST;
    state_ = LIBERA_LIVE_PREVIEW_RECONNECTING;
    asking_ = false;
    wait_ = kPauses[attempt_++];
}

/// The same editor with all checks again: a pasted one shows its certificate, one of this PC answers through its pipe too.
void LivePreviewSession::askAgain()
{
    if (target_.pipeName.empty()) return connect();
    closeSocket();
    state_ = LIBERA_LIVE_PREVIEW_RECONNECTING;
    asking_ = true;
    wait_ = 0;
    discovery_.begin({testPipe_, target_.pipeName, (flags_ & LIBERA_LIVE_PREVIEW_NEEDS_CERTIFICATE) != 0});
}

void LivePreviewSession::tickWait(double seconds)
{
    if (!asking_)
    {
        wait_ -= seconds;
        if (wait_ <= 0) askAgain();
        return;
    }
    auto result = PreviewDiscoveryResult{};
    if (!discovery_.poll(result)) return;
    asking_ = false;
    if (result.candidates.size() != 1) return lost();
    // Another process may have got the number of the old one: a different certificate or token is a different editor.
    const auto& found = result.candidates[0].connection;
    if (found.certificateFingerprint != target_.connection.certificateFingerprint ||
        found.accessToken != target_.connection.accessToken) return end(LIBERA_LIVE_PREVIEW_CONNECTION_LOST);
    target_ = std::move(result.candidates[0]);
    connect();
}

// ---- The socket, from any thread ----

auto LivePreviewSession::checkCertificate(std::uint64_t socket, const std::uint8_t* certificate, std::size_t size,
    std::string& token) -> LiberaResult
{
    auto der = std::vector<std::uint8_t>{};
    constexpr auto start = std::string_view{"-----"}; // DER starts with 0x30
    if (size > start.size() && std::memcmp(certificate, start.data(), start.size()) == 0)
    {
        if (!readPreviewCertificate({reinterpret_cast<const char*>(certificate), size}, der)) der.clear();
        certificate = der.data();
        size = der.size();
    }
    const auto lock = std::lock_guard{mutex_};
    if (socket == 0 || socket != socket_.id) return LIBERA_INVALID_HANDLE;
    token = previewTokenFor(socket_.connection, certificate, size);
    socket_.certificateChecked = !token.empty();
    socket_.wrongCertificate = token.empty();
    return token.empty() ? LIBERA_INVALID_ARGUMENT : LIBERA_OK;
}

auto LivePreviewSession::socketOpened(std::uint64_t socket) -> LiberaResult
{
    const auto lock = std::lock_guard{mutex_};
    if (socket == 0 || socket != socket_.id) return LIBERA_INVALID_HANDLE;
    if (!socket_.certificateChecked)
    {
        socket_.wrongCertificate = true;
        return LIBERA_INVALID_ARGUMENT;
    }
    socket_.opened = true;
    return LIBERA_OK;
}

auto LivePreviewSession::socketReceived(std::uint64_t socket, const std::uint8_t* bytes, std::size_t size, bool isText)
    -> LiberaResult
{
    const auto lock = std::lock_guard{mutex_};
    if (socket == 0 || socket != socket_.id) return LIBERA_INVALID_HANDLE;
    // Every piece is a full message, and the last one ends the frame.
    auto& frame = socket_.unfinished;
    const auto starts = frame.empty();
    const auto whole = starts ? frameSize(bytes, size) : socket_.unfinishedSize;
    if (isText || !socket_.opened || whole > kMaximumFrame || size != std::min(whole - frame.size(), kMaximumMessage))
    {
        socket_.badMessage = true;
        return LIBERA_INVALID_ARGUMENT;
    }
    if (starts)
    {
        if (socket_.messages.size() >= kQueuedMessages ||
            (!socket_.messages.empty() && socket_.messageBytes + whole > 2 * kMaximumFrame)) return LIBERA_BUSY;
        frame.reserve(whole);
        socket_.unfinishedSize = whole;
    }
    frame.insert(frame.end(), bytes, bytes + size);
    if (frame.size() < whole) return LIBERA_OK;
    socket_.messages.push_back(std::exchange(frame, {}));
    socket_.messageBytes += whole;
    return LIBERA_OK;
}

auto LivePreviewSession::socketClosed(std::uint64_t socket) -> LiberaResult
{
    const auto lock = std::lock_guard{mutex_};
    if (socket == 0 || socket != socket_.id) return LIBERA_INVALID_HANDLE;
    socket_.closed = true;
    return LIBERA_OK;
}

// ---- Each frame ----

void LivePreviewSession::tick(double seconds)
{
    inTick_ = true;
    struct Leave { bool& flag; ~Leave() { flag = false; } } leave{inTick_}; // an exception passes here too
    switch (state_)
    {
    case LIBERA_LIVE_PREVIEW_SEARCHING: tickSearch(); break;
    case LIBERA_LIVE_PREVIEW_CONNECTING:
    case LIBERA_LIVE_PREVIEW_CONNECTED: tickSocket(seconds); break;
    case LIBERA_LIVE_PREVIEW_RECONNECTING: tickWait(seconds); break;
    default: break;
    }
}

void LivePreviewSession::tickSocket(double seconds)
{
    const auto id = socketId_;
    const auto look = [this]
    {
        const auto lock = std::lock_guard{mutex_};
        struct { bool wrong, opened, over, bad; } now{socket_.wrongCertificate, socket_.opened,
            socket_.closed && socket_.messages.empty(), socket_.badMessage && socket_.messages.empty()};
        return now;
    };
    auto now = look();
    if (now.wrong) return end(LIBERA_LIVE_PREVIEW_WRONG_CERTIFICATE);
    if (state_ == LIBERA_LIVE_PREVIEW_CONNECTING)
    {
        wait_ += seconds;
        if (now.opened) opened();
        else if (now.bad) return end(LIBERA_LIVE_PREVIEW_BAD_MESSAGE);
        else if (now.over || wait_ > kConnectSeconds) return lost();
        else return;
    }
    if (reopen_ >= 0 && (reopen_ -= seconds) <= 0) return askAgain();
    receive();
    if (!current(id)) return;
    sendValues(seconds);
    statisticsWait_ -= seconds;
    if (current(id) && statisticsWait_ <= 0 && cursor_.hasProgram()) sendStatistics(program_, false);
    if (!current(id)) return;
    now = look();
    if (now.bad) return end(LIBERA_LIVE_PREVIEW_BAD_MESSAGE);
    if (now.over || sendFailed_) lost();
}

void LivePreviewSession::opened()
{
    state_ = LIBERA_LIVE_PREVIEW_CONNECTED;
    problem_ = LIBERA_LIVE_PREVIEW_NO_PROBLEM;
    wasConnected_ = true;
    cursor_.reset();
    awaitingPackage_ = rejectedPackage_ = false;
    signalSequence_ = -1;
    watched_.clear();
    valuesSent_ = false;
    statisticsWait_ = 0;
    lastStatistics_.clear();
    static_cast<void>(send(hello_));
}

auto LivePreviewSession::send(const std::string& text) -> bool
{
    if (state_ != LIBERA_LIVE_PREVIEW_CONNECTED || sendFailed_) return false;
    const auto id = socketId_;
    if (engine_.send(engine_.user, id, text.data(), text.size()) == LIBERA_OK) return true;
    if (current(id)) sendFailed_ = true; // the next tick ends the connection, never the engine's own call
    return false;
}

void LivePreviewSession::receive()
{
    const auto id = socketId_;
    for (auto count = 0; count < kMessagesInTick; ++count)
    {
        auto message = std::vector<std::uint8_t>{};
        {
            const auto lock = std::lock_guard{mutex_};
            if (socket_.messages.empty()) return;
            message = std::move(socket_.messages.front());
            socket_.messages.pop_front();
            socket_.messageBytes -= message.size();
        }
        const auto valid = handle(message);
        if (!current(id)) return; // a callback ended it
        if (!valid) return end(LIBERA_LIVE_PREVIEW_BAD_MESSAGE);
    }
}

auto LivePreviewSession::handle(const std::vector<std::uint8_t>& message) -> bool
{
    auto frame = FrameView{};
    if (decodeFrame(message.data(), message.size(), frame) != DecodeResult::Ok || frame.timeSeconds < 0) return false;
    if (frame.kind == Kind::Control) return handleControl(frame);
    if (frame.kind == Kind::Scene)
    {
        const auto request = readPreviewRequest(textOf(frame));
        if (request.type != "parameter_delta")
        {
            handleRequest(frame, request);
            return true;
        }
    }
    switch (cursor_.validate(frame))
    {
    case SequenceResult::Stale: return true;
    case SequenceResult::Resync:
        // Once: until the package comes, or while the author's last one does not play, more questions bring nothing new.
        if (!awaitingPackage_ && !rejectedPackage_) wantPackage();
        return true;
    case SequenceResult::Accept: break;
    }
    message_ = frame.sequence;
    switch (frame.kind)
    {
    case Kind::Program: handleProgram(frame); break;
    case Kind::Playback: handlePlayback(frame); break;
    case Kind::Scene: handleParameters(frame); break;
    case Kind::CompileError:
        cursor_.commit(frame);
        if (engine_.compileError) engine_.compileError(engine_.user, textOf(frame).data(), frame.payloadLength);
        break;
    default: break;
    }
    return true;
}

auto LivePreviewSession::handleControl(const FrameView& frame) -> bool
{
    const auto control = readPreviewControl(textOf(frame));
    switch (control.kind)
    {
    case PreviewControlKind::Invalid: return false;
    case PreviewControlKind::Unknown: return true;
    case PreviewControlKind::Motion:
        return engine_.setInstances(engine_.user, control.matrices.data(), static_cast<std::uint32_t>(control.matrices.size() / 16)) ==
            LIBERA_OK;
    case PreviewControlKind::Quality: engine_.setQuality(engine_.user, control.tier); return true;
    case PreviewControlKind::LodDistance: engine_.setLodDistance(engine_.user, control.distance); return true;
    case PreviewControlKind::Signals: handleSignals(control); return true;
    case PreviewControlKind::WatchValues:
        watched_ = control.nodes;
        values_.assign(watched_.size(), {});
        valuesSent_ = false;
        valuesWait_ = 0;
        return true;
    case PreviewControlKind::Reset:
        // The package of the other effect follows, whatever its number.
        cursor_.reset();
        program_ = message_ = 0;
        signalSequence_ = -1;
        awaitingPackage_ = rejectedPackage_ = false;
        engine_.reset(engine_.user);
        return true;
    }
    return true;
}

void LivePreviewSession::handleSignals(const PreviewControl& control)
{
    if (!cursor_.hasProgram()) return;
    if (control.numbered)
    {
        if (control.sequence <= static_cast<std::int64_t>(cursor_.sequence())) return;
        if (signalSequence_ >= 0 && control.baseSequence != signalSequence_)
        {
            if (!awaitingPackage_ && !rejectedPackage_) wantPackage();
            return;
        }
        signalSequence_ = control.baseSequence + static_cast<std::int64_t>(control.nodes.size());
    }
    engine_.sendSignals(engine_.user, control.nodes.front().data(), static_cast<std::uint32_t>(control.nodes.size()),
        control.timeSeconds);
}

void LivePreviewSession::handleRequest(const FrameView& frame, const PreviewRequest& request)
{
    if (request.type == "reconnect")
    {
        auto id = PreviewNodeId{};
        const auto valid = readPreviewId(request.requestId, id);
        const auto sent = send(previewAnswer(valid ? request.requestId : std::string{}, "reconnect",
            valid ? "" : "Invalid reconnect request UUID."));
        if (valid && sent) reopen_ = kReopenSeconds;
        return;
    }
    if (request.type.empty()) static_cast<void>(send(previewAnswer({}, {}, "Invalid scene request JSON.")));
    else if (engine_.answerRequest) engine_.answerRequest(engine_.user, textOf(frame).data(), frame.payloadLength);
    else static_cast<void>(send(previewAnswer(request.requestId, request.type, "This engine does not answer this question.")));
}

void LivePreviewSession::handleParameters(const FrameView& frame)
{
    const auto id = socketId_;
    auto adapter = DeltaAdapter{engine_, frame};
    const auto result = host::dispatchPackagePreviewFrame(frame, adapter);
    if (!current(id)) return;
    if (result == Result::Ok) cursor_.commit(frame);
    else wantPackage(); // the whole package has the value too
}

void LivePreviewSession::handleProgram(const FrameView& frame)
{
    const auto id = socketId_;
    char error[1024]{};
    awaitingPackage_ = false;
    const auto result = engine_.acceptPackage(engine_.user, frame.payload, frame.payloadLength, frame.flags & 1u, frame.playbackRate,
        frame.timeSeconds, error, sizeof(error));
    if (!current(id)) return;
    rejectedPackage_ = result != LIBERA_OK;
    if (rejectedPackage_) return sendStatistics(frame.sequence, true);
    cursor_.commit(frame);
    program_ = frame.sequence;
    signalSequence_ = -1;
    valuesSent_ = false;
    attempt_ = 0; // it works again: the next lost connection starts from the shortest pause
    static_cast<void>(send(previewAcknowledgement(program_)));
}

void LivePreviewSession::handlePlayback(const FrameView& frame)
{
    if (awaitingPackage_ || rejectedPackage_) return;
    const auto id = socketId_;
    const auto result = engine_.setPlayback(engine_.user, frame.flags & 1u, frame.playbackRate, frame.timeSeconds);
    if (!current(id)) return;
    if (result == LIBERA_OK) cursor_.commit(frame);
    else wantPackage();
}

void LivePreviewSession::wantPackage()
{
    awaitingPackage_ = true;
    rejectedPackage_ = false;
    static_cast<void>(send("{\"type\":\"resync\"}"));
}

void LivePreviewSession::requestPackage()
{
    if (state_ == LIBERA_LIVE_PREVIEW_CONNECTED) wantPackage();
}

// ---- What the editor shows about the running effect ----

void LivePreviewSession::sendValues(double seconds)
{
    valuesWait_ -= seconds;
    if (!engine_.readValues || watched_.empty() || !cursor_.hasProgram()) return;
    const auto id = socketId_;
    auto time = 0.0;
    std::fill(values_.begin(), values_.end(), LiberaLivePreviewValue{});
    engine_.readValues(engine_.user, watched_.front().data(), static_cast<std::uint32_t>(watched_.size()), &time, values_.data());
    if (!current(id) || (valuesWait_ > 0 && valuesSent_ && valuesProgram_ == program_ && valuesTime_ == time)) return;
    valuesWait_ = kValuesSeconds;
    const auto text = previewValues(program_, time, watched_, values_);
    if (text.empty() || !send(text)) return;
    valuesSent_ = true;
    valuesProgram_ = program_;
    valuesTime_ = time;
}

void LivePreviewSession::effectStopped()
{
    if (state_ == LIBERA_LIVE_PREVIEW_CONNECTED) sendStatistics(program_, true);
}

void LivePreviewSession::sendStatistics(std::uint64_t programSequence, bool stopped)
{
    statisticsWait_ = kStatisticsSeconds;
    if (!engine_.readStatistics) return;
    const auto id = socketId_;
    auto statistics = LiberaLivePreviewStatistics{};
    statistics.structSize = sizeof(statistics);
    engine_.readStatistics(engine_.user, &statistics);
    if (!current(id)) return;
    auto hasNews = false;
    auto text = previewStatistics(programSequence, statistics, hasNews);
    if (text.empty() || text == lastStatistics_ || (stopped && text.find("\"failure\":") == std::string::npos)) return;
    // Quiet until something happened; from then on every change, back to nothing too.
    if (lastStatistics_.empty() && !hasNews) return;
    if (send(text)) lastStatistics_ = std::move(text);
}

auto LivePreviewSession::status() const noexcept -> LiberaLivePreviewStatus
{
    auto out = LiberaLivePreviewStatus{};
    out.structSize = sizeof(out);
    out.state = state_;
    out.problem = problem_;
    out.candidateCount = static_cast<std::uint32_t>(candidates_.size());
    out.attemptCount = kAttempts;
    if (state_ == LIBERA_LIVE_PREVIEW_RECONNECTING)
    {
        out.attempt = attempt_;
        out.secondsToAttempt = asking_ ? 0 : std::max(wait_, 0.0);
    }
    out.programSequence = program_;
    out.messageSequence = message_;
    return out;
}

} // namespace liberafx::livepreview
