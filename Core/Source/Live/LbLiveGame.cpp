// #139 Live Game session and isolated spool endpoint (liberafx/engine/Live/LbLiveGame.h, docs/design/live-game-sessions.md).
#include "liberafx/engine/Live/LbLiveGame.h"
#include "liberafx/engine/Package/LbJson.h"
#include "LbLivePackage.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <random>
#include <system_error>
#include <unordered_map>

namespace liberafx::host {
namespace live_game_detail {

auto same(SessionId a, SessionId b) noexcept -> bool { return a.high == b.high && a.low == b.low; }

// UTF-8 text to a path in C++17 and C++20 (u8path is deprecated in C++20, std::u8string missing in C++17).
auto utf8Path(std::string_view text) -> std::filesystem::path
{
#if defined(__cpp_char8_t)
    return std::filesystem::path(std::u8string(text.begin(), text.end()));
#else
    return std::filesystem::u8path(text.begin(), text.end());
#endif
}

auto hex16(std::uint64_t value) -> std::string
{
    char text[17];
    std::snprintf(text, sizeof(text), "%016llx", static_cast<unsigned long long>(value));
    return text;
}

// Canonical Base64 only: no whitespace, correct padding, zero pad bits.
auto decodeBase64(std::string_view text, std::vector<std::uint8_t>& out) -> bool
{
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    out.clear();
    if (text.size() % 4 != 0) return false;
    out.reserve(text.size() / 4 * 3);
    for (std::size_t i = 0; i < text.size(); i += 4) {
        const auto last = i + 4 == text.size();
        const auto pad = last ? (text[i + 3] == '=' ? (text[i + 2] == '=' ? 2 : 1) : 0) : 0;
        int digits[4]{};
        for (auto k = 0; k < 4 - pad; ++k)
            if ((digits[k] = value(text[i + k])) < 0) return false;
        if (pad == 1 && (digits[2] & 0x3)) return false;
        if (pad == 2 && (digits[1] & 0xF)) return false;
        const auto bits = (std::uint32_t(digits[0]) << 18) | (std::uint32_t(digits[1]) << 12) |
            (std::uint32_t(digits[2]) << 6) | std::uint32_t(digits[3]);
        out.push_back(static_cast<std::uint8_t>(bits >> 16));
        if (pad < 2) out.push_back(static_cast<std::uint8_t>(bits >> 8));
        if (pad < 1) out.push_back(static_cast<std::uint8_t>(bits));
    }
    return true;
}

auto jsonString(std::string_view text) -> std::string
{
    auto out = std::string{"\""};
    for (const auto c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char escaped[7];
                std::snprintf(escaped, sizeof(escaped), "\\u%04x", static_cast<unsigned>(c));
                out += escaped;
            } else {
                out += c;
            }
        }
    }
    return out + "\"";
}

auto parseUnsigned(std::string_view text, int radix, std::uint64_t& out) -> bool
{
    if (text.empty() || text.size() > (radix == 16 ? 16u : 20u)) return false;
    auto value = std::uint64_t{};
    for (const auto c : text) {
        auto digit = 0;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (radix == 16 && c >= 'a' && c <= 'f') digit = c - 'a' + 10;
        else if (radix == 16 && c >= 'A' && c <= 'F') digit = c - 'A' + 10;
        else return false;
        if (value > (UINT64_MAX - static_cast<std::uint64_t>(digit)) / static_cast<std::uint64_t>(radix)) return false;
        value = value * static_cast<std::uint64_t>(radix) + static_cast<std::uint64_t>(digit);
    }
    out = value;
    return true;
}

// The debug transfer lease (debug-lease-v1): transport ownership, not a credential. A late disconnect from an old
// editor window must never clear a newer window's debug transfer.
auto validToken(std::string_view token) -> bool
{
    return token.size() == 32 &&
        std::all_of(token.begin(), token.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

} // namespace live_game_detail
using namespace live_game_detail;

auto resultName(Result result) -> std::string
{
    switch (result) {
    case Result::Ok: return "Ok";
    case Result::InvalidArgument: return "InvalidArgument";
    case Result::InvalidBinary: return "InvalidBinary";
    case Result::UnsupportedBinary: return "UnsupportedBinary";
    case Result::InsufficientWork: return "InsufficientWork";
    case Result::Busy: return "Busy";
    case Result::QueueRejected: return "QueueRejected";
    case Result::NotReady: return "NotReady";
    case Result::NodeNotFound: return "NodeNotFound";
    case Result::DivideByZero: return "DivideByZero";
    case Result::NonFinite: return "NonFinite";
    case Result::InvalidValueType: return "InvalidValueType";
    case Result::UnknownCustomNode: return "UnknownCustomNode";
    case Result::InvalidHandle: return "InvalidHandle";
    case Result::InstructionBudgetExceeded: return "InstructionBudgetExceeded";
    case Result::ArithmeticOverflow: return "ArithmeticOverflow";
    case Result::CounterOverflow: return "CounterOverflow";
    case Result::ValueReplaced: return "ValueReplaced";
    }
    return "RuntimeError" + std::to_string(static_cast<int>(result));
}

auto liveGameTarget(InstanceId id) -> std::string { return hex16(id.generation) + ":" + hex16(id.slot); }

// ---- Session ----

enum class InstanceRequestKind : std::uint8_t { Create, Finish, Destroy, Replace };

struct LiveGameSession::Impl final {
    struct Playback final {
        std::unique_ptr<LiveGamePlayback> effect;
        std::string label;
        std::uint64_t byteCount = 0;
        bool restartable = false;
    };
    struct Slot final {
        std::uint64_t generation = 1; // 0: exhausted
        std::unique_ptr<Playback> playback;
    };
    struct Request final {
        InstanceRequestKind kind{};
        InstanceId target{};
        ReplacementPolicy policy{};
        double seconds = kLbFinishWithoutTime;
        std::vector<std::uint8_t> bytes;
        std::string label;
        LiveGameCompletion completion;
        bool complete = false;
    };

    mutable std::mutex gate;
    std::vector<Slot> slots;
    std::deque<std::uint64_t> pending;
    std::unordered_map<std::uint64_t, std::unique_ptr<Request>> requests;
    SessionId id{};
    std::uint64_t sequence = 0, queuedBytes = 0, activeBytes = 0, maxOwnedBytes = 0;
    std::uint32_t requestCapacity = 0;
    bool closing = false, closed = false, processing = false, suppressDebugDraw = true;

    auto findSlot(InstanceId target) -> Slot*
    {
        if (!same(target.session, id) || target.incarnation != 1 || target.slot >= slots.size()) return nullptr;
        auto& slot = slots[static_cast<std::size_t>(target.slot)];
        return slot.playback && slot.generation == target.generation ? &slot : nullptr;
    }
    auto idFor(std::size_t index) const -> InstanceId { return {id, 1, slots[index].generation, index}; }

    auto submit(InstanceRequestKind kind, InstanceId target, const std::uint8_t* bytes, std::size_t count,
        std::string_view label, ReplacementPolicy policy, RequestId& out,
        double seconds = kLbFinishWithoutTime) -> Result
    {
        out = {};
        auto lock = std::lock_guard<std::mutex>(gate);
        if (closed || (closing && kind != InstanceRequestKind::Destroy)) return Result::NotReady;
        if (kind != InstanceRequestKind::Create && (!same(target.session, id) || target.incarnation != 1))
            return Result::InvalidHandle;
        const auto carriesBytes = kind == InstanceRequestKind::Create || kind == InstanceRequestKind::Replace;
        if (count > kLbLiveGameMaxPackageBytes || (carriesBytes && (!bytes || count == 0))) return Result::InvalidArgument;
        if (requests.size() >= requestCapacity || queuedBytes + activeBytes + count > maxOwnedBytes)
            return Result::QueueRejected;
        if (sequence == UINT64_MAX) return Result::CounterOverflow;
        auto request = std::make_unique<Request>();
        request->kind = kind;
        request->target = target;
        request->policy = policy;
        request->seconds = seconds;
        if (carriesBytes) request->bytes.assign(bytes, bytes + count);
        request->label = label.empty() ? std::string{"Live effect"} : std::string(label.substr(0, 128));
        out = {id, 1, ++sequence};
        request->completion.request = out;
        request->completion.instance = target;
        queuedBytes += request->bytes.size();
        pending.push_back(out.sequence);
        requests.emplace(out.sequence, std::move(request));
        return Result::Ok;
    }

    auto execute(LiveGameEngine& engine, Request& request) -> Result
    {
        auto* slot = request.kind == InstanceRequestKind::Create ? nullptr : findSlot(request.target);
        if (request.kind != InstanceRequestKind::Create && !slot) return Result::InvalidHandle;
        if (request.kind == InstanceRequestKind::Destroy) {
            const auto count = slot->playback->byteCount;
            slot->playback.reset();
            auto lock = std::lock_guard<std::mutex>(gate);
            activeBytes -= count;
            slot->generation = slot->generation == UINT64_MAX ? 0 : slot->generation + 1;
            return Result::Ok;
        }
        if (request.kind == InstanceRequestKind::Finish) return slot->playback->effect->finish(request.seconds);
        if (request.kind == InstanceRequestKind::Replace &&
            (request.policy != ReplacementPolicy::Restart || !slot->playback->restartable ||
                validateLiveRestart(request.bytes.data(), request.bytes.size()) != Result::Ok)) {
            request.completion.error = "Only explicit Restart of root-render numeric/manual-lifetime packages is "
                "supported. Children, signals, game I/O, GPU and state migration are rejected.";
            return Result::UnsupportedBinary;
        }
        if (!engine.ready()) return Result::NotReady;
        if (request.kind == InstanceRequestKind::Create) {
            for (auto& available : slots)
                if (!available.playback && available.generation) { slot = &available; break; }
            if (!slot) return Result::QueueRejected;
        }
        auto candidate = std::make_unique<Playback>();
        candidate->label = request.kind == InstanceRequestKind::Create ? request.label : slot->playback->label;
        candidate->byteCount = request.bytes.size();
        // Synchronous preflight and start; no candidate survives a failure.
        const auto created = engine.create(request.bytes.data(), request.bytes.size(), !suppressDebugDraw,
            candidate->effect, request.completion.error);
        if (created != Result::Ok) return created;
        if (!candidate->effect) return Result::NotReady;
        candidate->restartable = validateLiveRestart(request.bytes.data(), request.bytes.size()) == Result::Ok;
        auto previous = std::move(slot->playback);
        {
            auto lock = std::lock_guard<std::mutex>(gate);
            activeBytes += candidate->byteCount;
            if (previous) activeBytes -= previous->byteCount;
        }
        slot->playback = std::move(candidate);
        previous.reset();
        engine.commit(*slot->playback->effect);
        request.completion.instance = idFor(static_cast<std::size_t>(slot - slots.data()));
        return Result::Ok;
    }
};

LiveGameSession::LiveGameSession() : impl_(std::make_unique<Impl>()) {}
LiveGameSession::~LiveGameSession() = default;

auto LiveGameSession::create(const LiveGameLimits& limits) -> std::unique_ptr<LiveGameSession>
{
    if (!limits.instanceCapacity || limits.instanceCapacity > 256 || !limits.requestCapacity ||
        limits.requestCapacity > 1024 || limits.maxOwnedBytes < kLbLiveGameMaxPackageBytes)
        return {};
    auto session = std::unique_ptr<LiveGameSession>(new LiveGameSession());
    auto& state = *session->impl_;
    state.slots.resize(limits.instanceCapacity);
    state.requestCapacity = limits.requestCapacity;
    state.maxOwnedBytes = limits.maxOwnedBytes;
    auto device = std::random_device{};
    auto next = [&] { return (std::uint64_t{device()} << 32) ^ std::uint64_t{device()}; };
    do state.id = {next(), next()};
    while (!state.id.high && !state.id.low);
    return session;
}

auto LiveGameSession::id() const noexcept -> SessionId { return impl_->id; }

auto LiveGameSession::submitCreate(const std::uint8_t* bytes, std::size_t count, std::string_view label, RequestId& out)
    -> Result
{
    return impl_->submit(InstanceRequestKind::Create, {}, bytes, count, label, ReplacementPolicy::Restart, out);
}
auto LiveGameSession::submitReplace(InstanceId target, const std::uint8_t* bytes, std::size_t count,
    ReplacementPolicy policy, RequestId& out) -> Result
{
    return impl_->submit(InstanceRequestKind::Replace, target, bytes, count, {}, policy, out);
}
auto LiveGameSession::submitDestroy(InstanceId target, RequestId& out) -> Result
{
    return impl_->submit(InstanceRequestKind::Destroy, target, nullptr, 0, {}, {}, out);
}
auto LiveGameSession::submitFinish(InstanceId target, RequestId& out, double seconds) -> Result
{
    return impl_->submit(InstanceRequestKind::Finish, target, nullptr, 0, {}, {}, out, seconds);
}

auto LiveGameSession::takeCompletion(RequestId request, LiveGameCompletion& out) -> Result
{
    auto& state = *impl_;
    auto lock = std::lock_guard<std::mutex>(state.gate);
    if (!same(request.session, state.id) || request.incarnation != 1) return Result::InvalidHandle;
    const auto found = state.requests.find(request.sequence);
    if (found == state.requests.end()) return Result::InvalidHandle;
    if (!found->second->complete) return Result::NotReady;
    out = found->second->completion;
    state.requests.erase(found);
    return Result::Ok;
}

auto LiveGameSession::process(LiveGameEngine& engine, std::uint32_t limit) -> Result
{
    auto& state = *impl_;
    if (state.processing) return Result::Busy;
    state.processing = true;
    for (auto index = 0u; index < limit; ++index) {
        Impl::Request* request = nullptr;
        {
            auto lock = std::lock_guard<std::mutex>(state.gate);
            if (state.pending.empty()) break;
            request = state.requests.at(state.pending.front()).get();
            state.pending.pop_front();
        }
        auto result = Result::NotReady;
        try {
            result = state.execute(engine, *request);
        } catch (...) {
            request->completion.error = "The engine failed while applying the request.";
        }
        auto lock = std::lock_guard<std::mutex>(state.gate);
        state.queuedBytes -= request->bytes.size();
        request->bytes.clear();
        request->bytes.shrink_to_fit();
        request->completion.result = result;
        request->complete = true;
    }
    state.processing = false;
    return Result::Ok;
}

auto LiveGameSession::list() const -> std::vector<LiveGameInstance>
{
    auto result = std::vector<LiveGameInstance>{};
    for (std::size_t index = 0; index < impl_->slots.size(); ++index) {
        const auto& slot = impl_->slots[index];
        if (!slot.playback) continue;
        const auto& effect = *slot.playback->effect;
        result.push_back({impl_->idFor(index), slot.playback->label, effect.finished(), effect.renderCount()});
    }
    return result;
}

auto LiveGameSession::find(InstanceId target) const -> LiveGamePlayback*
{
    auto* slot = impl_->findSlot(target);
    return slot ? slot->playback->effect.get() : nullptr;
}

auto LiveGameSession::attachDebugDraw() -> Result
{
    if (impl_->processing || impl_->closing || impl_->closed) return Result::NotReady;
    impl_->suppressDebugDraw = false; // cleared instances are never resurrected
    return Result::Ok;
}

auto LiveGameSession::disconnectDebugDraw() -> Result
{
    if (impl_->processing) return Result::Busy;
    impl_->suppressDebugDraw = true;
    for (auto& slot : impl_->slots)
        if (slot.playback) slot.playback->effect->clearDebugDraw();
    return Result::Ok;
}

auto LiveGameSession::close() -> Result
{
    auto& state = *impl_;
    if (state.processing) return Result::Busy;
    disconnectDebugDraw();
    auto lock = std::lock_guard<std::mutex>(state.gate);
    state.closing = true;
    for (const auto& slot : state.slots)
        if (slot.playback) return Result::NotReady;
    if (!state.requests.empty()) return Result::NotReady;
    state.closed = true;
    return Result::Ok;
}

auto LiveGameSession::shutdown() -> Result
{
    auto& state = *impl_;
    if (state.processing) return Result::Busy;
    {
        auto lock = std::lock_guard<std::mutex>(state.gate);
        state.closing = state.closed = true;
        for (const auto sequence : state.pending) {
            auto& request = *state.requests.at(sequence);
            request.bytes.clear();
            request.complete = true;
            request.completion.result = Result::NotReady;
            request.completion.error = "Engine owner shut down before application.";
        }
        state.pending.clear();
        state.queuedBytes = 0;
    }
    for (auto& slot : state.slots) slot.playback.reset();
    auto lock = std::lock_guard<std::mutex>(state.gate);
    state.activeBytes = 0;
    return Result::Ok;
}

// ---- Endpoint ----

struct LiveGameEndpoint::Impl final {
    LiveGameSession* session = nullptr;
    AssetOverrideRegistry* overrides = nullptr;
    std::string engineId;
    std::filesystem::path directory;
    std::string directoryText, identity, lastError;
    std::uint64_t lastSequence = 0;
    bool waiting = false;
    std::string waitingSequence;
    RequestId waitingRequest{};
    std::string unsent; // an answer that could not be written, because somebody has the old one open
    std::chrono::steady_clock::time_point unsentSince{};
    std::string debugOwner;
    bool debugOwnerRequired = false;

    auto publish(const char* name, const std::string& text) -> bool
    {
        auto error = std::error_code{};
        const auto path = directory / name;
        auto temporary = path;
        temporary += ".tmp";
        {
            auto file = std::ofstream(temporary, std::ios::binary | std::ios::trunc);
            if (!file || !file.write(text.data(), static_cast<std::streamsize>(text.size()))) return false;
        }
        std::filesystem::rename(temporary, path, error);
        if (error) {
            std::filesystem::remove(path, error);
            std::filesystem::rename(temporary, path, error);
        }
        return !error;
    }

    void reply(const std::string& sequence, Result result, std::string_view error, std::string_view target = {},
        std::string_view asset = {})
    {
        auto text = std::string{"{\"protocol\":1,\"session\":"} + jsonString(identity) + ",\"sequence\":" +
            (sequence.empty() ? std::string{"null"} : jsonString(sequence)) + ",\"result\":" + jsonString(resultName(result)) +
            ",\"error\":" + (error.empty() ? std::string{"null"} : jsonString(error)) +
            ",\"target\":" + (target.empty() ? std::string{"null"} : jsonString(target)) +
            ",\"asset\":" + (asset.empty() ? std::string{"null"} : jsonString(asset)) + ",\"overrides\":[";
        // #141: every response lists the game's asset overrides (process-wide, so also ones an earlier connection made).
        auto firstOverride = true;
        for (const auto& item : overrides->list()) {
            text += (firstOverride ? "" : ",") + std::string{"{\"asset\":"} + jsonString(assetIdText(item.asset)) +
                ",\"label\":" + jsonString(item.label) + ",\"bytes\":" + std::to_string(item.byteCount) +
                ",\"revision\":" + std::to_string(item.revision) + "}";
            firstOverride = false;
        }
        text += "],\"instances\":[";
        auto first = true;
        for (const auto& live : session->list()) {
            text += (first ? "" : ",") + std::string{"{\"target\":"} + jsonString(liveGameTarget(live.id)) +
                ",\"label\":" + jsonString(live.label) + ",\"finished\":" + (live.finished ? "true" : "false") +
                ",\"renderCount\":" + std::to_string(live.renderCount) + "}";
            first = false;
        }
        text += "]}";
        lastError = std::string(error);
        if (publish("response.json", text)) return;
        unsent = std::move(text);
        unsentSince = std::chrono::steady_clock::now();
    }

    // Writes the waiting answer. False while it waits; one that is older than the editor's deadline is dropped.
    auto sendWaiting() -> bool
    {
        if (!publish("response.json", unsent)) {
            if (std::chrono::steady_clock::now() - unsentSince < std::chrono::seconds(10)) return false;
            lastError = "Could not publish the live-session response.";
        }
        unsent.clear();
        return true;
    }

    auto matchesOwner(std::string_view owner) const -> bool { return validToken(owner) && owner == debugOwner; }
    auto allowsMutation(std::string_view owner) const -> bool
    {
        return (!debugOwnerRequired && owner.empty()) || matchesOwner(owner);
    }

    // #141: "asset-override" (packageBase64, label), "asset-revoke" (asset) and "asset-revoke-all" act on the asset
    // override registry at once; they never touch the session's playbacks or any running host.
    void handleAsset(std::string_view operation, const json::Value& command, const std::string& sequenceText,
        LiveGameEngine& engine)
    {
        if (operation == "asset-revoke-all") {
            overrides->revokeAll();
            reply(sequenceText, Result::Ok, {});
            return;
        }
        if (operation == "asset-revoke") {
            auto asset = AssetId{};
            if (!parseAssetId(command["asset"].string(), asset)) {
                reply(sequenceText, Result::InvalidArgument, "Invalid asset identity.");
                return;
            }
            const auto result = overrides->revoke(asset);
            reply(sequenceText, result, result == Result::Ok ? std::string_view{} : "The asset has no override.", {},
                assetIdText(asset));
            return;
        }
        auto package = std::vector<std::uint8_t>{};
        const auto encoded = command["packageBase64"].string();
        if (encoded.size() > (kLbAssetOverrideMaxPackageBytes + 2) / 3 * 4 || !decodeBase64(encoded, package) ||
            package.empty()) {
            reply(sequenceText, Result::InvalidArgument, "Supply at most 16 MiB compiled LFXP bytes as Base64.");
            return;
        }
        auto asset = AssetId{};
        auto error = std::string{};
        const auto result = overrides->add(package.data(), package.size(), engineId, command["label"].string(),
            [&engine](EngineAssetKind kind, std::string_view path) { return engine.hasAsset(kind, path); }, asset, error);
        reply(sequenceText, result, error, {}, result == Result::Ok ? assetIdText(asset) : std::string{});
    }

    void handle(const json::Value& command, LiveGameEngine& engine)
    {
        const auto sequenceText = std::string(command["sequence"].string());
        auto sequence = std::uint64_t{};
        if (!command.isObject() || command["protocol"].integer(-1) != static_cast<std::int64_t>(kLbLiveGameProtocol) ||
            command["session"].string() != identity || !parseUnsigned(sequenceText, 10, sequence) ||
            sequence <= lastSequence) {
            reply(sequenceText, Result::InvalidHandle, "Wrong session/protocol or replayed sequence.");
            return;
        }
        lastSequence = sequence;
        const auto operation = command["operation"].string();
        const auto owner = command["debugOwner"].string();
        if (operation == "list") {
            reply(sequenceText, Result::Ok, {});
            return;
        }
        if (operation == "debug-attach") {
            if (!validToken(owner)) {
                reply(sequenceText, Result::InvalidArgument, "Invalid debug transfer owner.");
                return;
            }
            auto result = session->disconnectDebugDraw();
            if (result == Result::Ok) result = session->attachDebugDraw();
            if (result == Result::Ok) {
                debugOwner = std::string(owner);
                debugOwnerRequired = true;
            }
            reply(sequenceText, result, result == Result::Ok ? std::string_view{} : "Debug transfer attach failed.");
            return;
        }
        if (operation == "debug-disconnect") {
            if (!matchesOwner(owner)) {
                reply(sequenceText, Result::InvalidHandle, "Stale debug transfer owner; no playback was modified.");
                return;
            }
            const auto result = session->disconnectDebugDraw();
            if (result == Result::Ok) debugOwner.clear();
            reply(sequenceText, result, result == Result::Ok ? std::string_view{} : "Debug cleanup failed.");
            return;
        }
        const auto assetOperation =
            operation == "asset-override" || operation == "asset-revoke" || operation == "asset-revoke-all";
        if (!assetOperation && operation != "create" && operation != "replace" && operation != "destroy" &&
            operation != "end") {
            reply(sequenceText, Result::InvalidArgument, "Unknown operation.");
            return;
        }
        if (!allowsMutation(owner)) {
            reply(sequenceText, Result::InvalidHandle, "Stale debug transfer owner; reconnect explicitly.");
            return;
        }
        if (assetOperation) {
            handleAsset(operation, command, sequenceText, engine);
            return;
        }
        auto target = InstanceId{session->id(), 1, 0, 0};
        if (operation != "create") {
            const auto text = command["target"].string();
            const auto colon = text.find(':');
            if (colon == std::string_view::npos || !parseUnsigned(text.substr(0, colon), 16, target.generation) ||
                !parseUnsigned(text.substr(colon + 1), 16, target.slot)) {
                reply(sequenceText, Result::InvalidHandle, "Invalid selected target.");
                return;
            }
        }
        auto package = std::vector<std::uint8_t>{};
        if (operation == "create" || operation == "replace") {
            const auto encoded = command["packageBase64"].string();
            if (encoded.size() > (kLbLiveGameMaxPackageBytes + 2) / 3 * 4 || !decodeBase64(encoded, package) ||
                package.empty()) {
                reply(sequenceText, Result::InvalidArgument, "Supply at most 16 MiB compiled LFXP bytes as Base64.");
                return;
            }
        }
        auto request = RequestId{};
        auto result = Result::InvalidArgument;
        if (operation == "create") {
            result = session->submitCreate(package.data(), package.size(), command["label"].string(), request);
        } else if (operation == "replace") {
            if (command["policy"].string() != "restart") {
                reply(sequenceText, Result::UnsupportedBinary,
                    "Explicit restart policy is required; state migration is unsupported.");
                return;
            }
            result = session->submitReplace(target, package.data(), package.size(), ReplacementPolicy::Restart, request);
        } else if (operation == "destroy") {
            result = session->submitDestroy(target, request);
        } else if (operation == "end") {
            result = session->submitFinish(target, request);
        } else {
            reply(sequenceText, Result::InvalidArgument, "Unknown operation.");
            return;
        }
        if (result != Result::Ok) {
            reply(sequenceText, result, "Request was not accepted.");
            return;
        }
        waiting = true;
        waitingSequence = sequenceText;
        waitingRequest = request;
    }
};

LiveGameEndpoint::LiveGameEndpoint() : impl_(std::make_unique<Impl>()) {}
LiveGameEndpoint::~LiveGameEndpoint() { close(); }

auto LiveGameEndpoint::open(std::string_view root, std::string_view engine, LiveGameSession& session,
    std::uint32_t processId, AssetOverrideRegistry* overrides) -> Result
{
    auto& state = *impl_;
    close();
    auto error = std::error_code{};
    const auto rootPath = utf8Path(root);
    const auto status = std::filesystem::symlink_status(rootPath, error);
    if (root.empty() || !rootPath.is_absolute() || error || status.type() != std::filesystem::file_type::directory) {
        state.lastError = "Supply an existing private absolute isolated session root (not a project or link).";
        return Result::InvalidArgument;
    }
    if (engine.empty() || engine.size() > 64 ||
        !std::all_of(engine.begin(), engine.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) ||
            c == '_' || c == '.' || c == '-'; })) {
        state.lastError = "Invalid engine id.";
        return Result::InvalidArgument;
    }
    auto prefix = std::string(engine);
    std::transform(prefix.begin(), prefix.end(), prefix.begin(),
        [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    state.session = &session;
    state.overrides = overrides ? overrides : &processAssetOverrides();
    state.engineId = std::string(engine);
    state.identity = hex16(session.id().high) + hex16(session.id().low);
    state.directory = rootPath / (prefix + "-" + state.identity);
    std::filesystem::create_directory(state.directory, error);
    if (error) {
        state.lastError = "Could not create the isolated endpoint directory.";
        state.session = nullptr;
        return Result::NotReady;
    }
    const auto u8 = state.directory.u8string();
    state.directoryText.assign(u8.begin(), u8.end());
    state.lastSequence = 0;
    state.waiting = false;
    state.debugOwner.clear();
    state.debugOwnerRequired = false;
    session.disconnectDebugDraw(); // a new connection cannot inherit a debug transfer
    const auto descriptor = std::string{"{\"protocol\":1,\"session\":"} + jsonString(state.identity) +
        ",\"engine\":" + jsonString(engine) + ",\"transport\":\"isolated-local-spool\"," +
        "\"supportedUpdate\":\"restart-root-render-v1-v2\",\"debugDisconnect\":\"debug-lease-v1\"," +
        "\"assetOverride\":\"asset-override-v1\",\"process\":" +
        std::to_string(processId) + "}";
    if (!state.publish("endpoint.json", descriptor)) {
        state.lastError = "Could not publish the endpoint descriptor.";
        state.session = nullptr;
        return Result::NotReady;
    }
    state.lastError.clear();
    return Result::Ok;
}

void LiveGameEndpoint::pump(LiveGameEngine& engine)
{
    auto& state = *impl_;
    if (!state.session) return;
    auto sequence = std::string{};
    try {
        state.session->process(engine);
        if (state.waiting) {
            auto completion = LiveGameCompletion{};
            const auto taken = state.session->takeCompletion(state.waitingRequest, completion);
            if (taken == Result::NotReady) return;
            const auto ok = taken == Result::Ok;
            state.reply(state.waitingSequence, ok ? completion.result : taken,
                ok ? std::string_view(completion.error) : "Completion is no longer available.",
                ok && completion.result == Result::Ok ? liveGameTarget(completion.instance) : std::string{});
            state.waiting = false;
        }
        // No new command before the last answer is out: an answer never belongs to another sequence.
        if (!state.unsent.empty() && !state.sendWaiting()) return;
        auto error = std::error_code{};
        const auto path = state.directory / "request.json";
        const auto status = std::filesystem::symlink_status(path, error);
        if (error || status.type() == std::filesystem::file_type::not_found) return;
        if (status.type() != std::filesystem::file_type::regular ||
            std::filesystem::file_size(path, error) > kLbLiveGameMaxRequestBytes || error) {
            std::filesystem::remove(path, error);
            state.reply({}, Result::InvalidArgument, "Linked or oversized request rejected.");
            return;
        }
        auto text = std::string{};
        {
            // Windows refuses a new file while somebody else (a virus scanner) has it open. The command stays for the next frame.
            auto file = std::ifstream(path, std::ios::binary);
            if (!file) return;
            text.assign(std::istreambuf_iterator<char>(file), {});
        }
        // Not taken away: not carried out yet, else the next frame would answer it again as a repeat.
        if (!std::filesystem::remove(path, error)) return;
        auto command = json::Value{};
        if (!json::parse(text, command) || !command.isObject()) {
            state.reply({}, Result::InvalidArgument, "Malformed command.");
            return;
        }
        sequence = std::string(command["sequence"].string());
        state.handle(command, engine);
    } catch (const std::exception& failure) {
        // A malformed local command must not stop earlier playback.
        state.reply(sequence, Result::InvalidArgument, failure.what());
    }
}

void LiveGameEndpoint::close()
{
    auto& state = *impl_;
    if (!state.directory.empty()) {
        auto error = std::error_code{};
        std::filesystem::remove(state.directory / "endpoint.json", error);
    }
    state.session = nullptr;
    state.waiting = false;
    state.unsent.clear();
}

auto LiveGameEndpoint::directory() const -> const std::string& { return impl_->directoryText; }
auto LiveGameEndpoint::lastError() const -> const std::string& { return impl_->lastError; }

} // namespace liberafx::host
