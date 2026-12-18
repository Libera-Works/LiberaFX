// #139 Live Game through the C ABI (liberafx/LbInteropLiveGame.h).
#include "liberafx/LbInteropLiveGame.h"
#include "liberafx/host/LbLiveGame.h"
#include "LbInteropInternal.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <new>
#include <string>
#include <vector>

using liberafx::interop_detail::toLiberaResult;

namespace interop_live_game_detail {

// LiberaResult from an engine callback as a Core result; codes Core has no name for keep their reason in error.
auto fromCallback(std::int32_t value, std::string& error) -> liberafx::Result
{
    if (value >= 0 && value <= 14) return static_cast<liberafx::Result>(value);
    if (value == LIBERA_COUNTER_OVERFLOW) return liberafx::Result::CounterOverflow;
    if (value == LIBERA_ARITHMETIC_OVERFLOW) return liberafx::Result::ArithmeticOverflow;
    error = (value == LIBERA_OUT_OF_MEMORY ? "OutOfMemory" : value == LIBERA_INTERNAL_ERROR ? "InternalError" :
        "RuntimeError" + std::to_string(value)) + (error.empty() ? std::string{} : ": " + error);
    return liberafx::Result::NotReady;
}

auto copyText(const std::string& text, uint8_t* destination, uint64_t capacity, uint64_t* outByteCount) -> LiberaResult
{
    if (!outByteCount) return LIBERA_INVALID_ARGUMENT;
    *outByteCount = text.size();
    if (text.empty()) return LIBERA_OK;
    if (!destination || capacity < text.size()) return LIBERA_INSUFFICIENT_WORK;
    std::memcpy(destination, text.data(), text.size());
    return LIBERA_OK;
}

class CallbackPlayback final : public liberafx::host::LiveGamePlayback {
public:
    CallbackPlayback(const LiberaLiveGameEngine& engine, uint64_t playback) : engine_(engine), playback_(playback) {}
    ~CallbackPlayback() override { engine_.release(engine_.user, playback_); }
    auto finish(double seconds) -> liberafx::Result override
    {
        auto error = std::string{};
        return fromCallback(engine_.finish(engine_.user, playback_, seconds), error);
    }
    auto finished() const -> bool override { return engine_.finished(engine_.user, playback_) != 0; }
    auto renderCount() const -> std::uint32_t override { return engine_.renderCount(engine_.user, playback_); }
    void clearDebugDraw() override
    {
        if (engine_.clearDebugDraw) engine_.clearDebugDraw(engine_.user, playback_);
    }
    auto handle() const noexcept -> uint64_t { return playback_; }

private:
    const LiberaLiveGameEngine& engine_;
    uint64_t playback_;
};

class CallbackEngine final : public liberafx::host::LiveGameEngine {
public:
    explicit CallbackEngine(const LiberaLiveGameEngine& table) : table_(table) {}
    auto ready() const -> bool override { return !table_.ready || table_.ready(table_.user) != 0; }
    auto create(const std::uint8_t* bytes, std::size_t count, bool debugDraw,
        std::unique_ptr<liberafx::host::LiveGamePlayback>& out, std::string& error) -> liberafx::Result override
    {
        char message[512]{};
        auto playback = uint64_t{};
        const auto value = table_.create(table_.user, bytes, count, debugDraw ? 1u : 0u, &playback, message,
            sizeof(message));
        message[sizeof(message) - 1] = 0;
        error = message;
        const auto result = fromCallback(value, error);
        if (result != liberafx::Result::Ok) return result;
        if (!playback) {
            error = "The engine made no playback.";
            return liberafx::Result::NotReady;
        }
        out = std::make_unique<CallbackPlayback>(table_, playback);
        return liberafx::Result::Ok;
    }
    void commit(liberafx::host::LiveGamePlayback& playback) override
    {
        if (table_.commit) table_.commit(table_.user, static_cast<CallbackPlayback&>(playback).handle());
    }
    auto hasAsset(liberafx::host::EngineAssetKind kind, std::string_view path) -> bool override
    {
        return !table_.hasAsset || table_.hasAsset(table_.user, static_cast<uint32_t>(kind),
            reinterpret_cast<const uint8_t*>(path.data()), path.size()) != 0;
    }

private:
    const LiberaLiveGameEngine& table_;
};

} // namespace interop_live_game_detail
using namespace interop_live_game_detail;

struct LiberaLiveGame final {
    LiberaLiveGameEngine table{};
    std::unique_ptr<CallbackEngine> engine;
    std::unique_ptr<liberafx::host::LiveGameSession> session;
    liberafx::host::LiveGameEndpoint endpoint;
    bool endpointOpen = false;
    std::vector<liberafx::host::LiveGameInstance> listed;
};

namespace interop_live_game_detail {

template <class Function>
auto guardedGame(LiberaLiveGameHandle game, Function function) noexcept -> LiberaResult
{
    if (!game || !game->session) return LIBERA_INVALID_HANDLE;
    try {
        return function(*game);
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    } catch (...) {
        return LIBERA_INTERNAL_ERROR;
    }
}

auto target(const LiberaLiveGame& game, LiberaLiveGameTarget id) -> liberafx::InstanceId
{
    return {game.session->id(), 1, id.generation, id.slot};
}

auto request(const LiberaLiveGame& game, uint64_t sequence) -> liberafx::RequestId
{
    return {game.session->id(), 1, sequence};
}

} // namespace interop_live_game_detail
using namespace interop_live_game_detail;

extern "C" {

LiberaResult LIBERA_INTEROP_CALL libera_live_game_create(const LiberaLiveGameLimits* limits,
    const LiberaLiveGameEngine* engine, LiberaLiveGameHandle* out)
{
    if (!out) return LIBERA_INVALID_ARGUMENT;
    *out = nullptr;
    // #141 appended hasAsset: a table that ends before it is accepted, as if hasAsset were NULL.
    if (!engine || engine->structSize < offsetof(LiberaLiveGameEngine, hasAsset) || !engine->create ||
        !engine->finish || !engine->finished || !engine->renderCount || !engine->release)
        return LIBERA_INVALID_ARGUMENT;
    auto settings = liberafx::host::LiveGameLimits{};
    if (limits) {
        if (limits->structSize < sizeof(LiberaLiveGameLimits) || limits->reserved) return LIBERA_INVALID_ARGUMENT;
        settings = {limits->instanceCapacity, limits->requestCapacity, limits->maxOwnedBytes};
    }
    try {
        auto game = std::make_unique<LiberaLiveGame>();
        std::memcpy(&game->table, engine, std::min<std::size_t>(engine->structSize, sizeof(LiberaLiveGameEngine)));
        game->engine = std::make_unique<CallbackEngine>(game->table);
        game->session = liberafx::host::LiveGameSession::create(settings);
        if (!game->session) return LIBERA_INVALID_ARGUMENT;
        *out = game.release();
        return LIBERA_OK;
    } catch (const std::bad_alloc&) {
        return LIBERA_OUT_OF_MEMORY;
    } catch (...) {
        return LIBERA_INTERNAL_ERROR;
    }
}

void LIBERA_INTEROP_CALL libera_live_game_destroy(LiberaLiveGameHandle game)
{
    if (!game) return;
    try {
        game->endpoint.close();
        game->listed.clear();
        game->session->shutdown();
    } catch (...) {
    }
    delete game;
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_session_id(LiberaLiveGameHandle game, uint64_t* outHigh,
    uint64_t* outLow)
{
    if (!outHigh || !outLow) return LIBERA_INVALID_ARGUMENT;
    return guardedGame(game, [&](LiberaLiveGame& state) -> LiberaResult {
        *outHigh = state.session->id().high;
        *outLow = state.session->id().low;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_submit_create(LiberaLiveGameHandle game, const uint8_t* bytes,
    uint64_t count, const uint8_t* label, uint64_t labelLength, uint64_t* outRequest)
{
    if (!outRequest || (labelLength && !label)) return LIBERA_INVALID_ARGUMENT;
    return guardedGame(game, [&](LiberaLiveGame& state) -> LiberaResult {
        auto id = liberafx::RequestId{};
        const auto result = state.session->submitCreate(bytes, static_cast<std::size_t>(count),
            std::string_view(reinterpret_cast<const char*>(label), static_cast<std::size_t>(labelLength)), id);
        *outRequest = id.sequence;
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_submit_replace(LiberaLiveGameHandle game,
    LiberaLiveGameTarget instance, const uint8_t* bytes, uint64_t count, uint32_t restart, uint64_t* outRequest)
{
    if (!outRequest) return LIBERA_INVALID_ARGUMENT;
    return guardedGame(game, [&](LiberaLiveGame& state) -> LiberaResult {
        auto id = liberafx::RequestId{};
        const auto result = state.session->submitReplace(target(state, instance), bytes,
            static_cast<std::size_t>(count),
            restart ? liberafx::ReplacementPolicy::Restart : liberafx::ReplacementPolicy::PreserveState, id);
        *outRequest = id.sequence;
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_submit_destroy(LiberaLiveGameHandle game,
    LiberaLiveGameTarget instance, uint64_t* outRequest)
{
    if (!outRequest) return LIBERA_INVALID_ARGUMENT;
    return guardedGame(game, [&](LiberaLiveGame& state) -> LiberaResult {
        auto id = liberafx::RequestId{};
        const auto result = state.session->submitDestroy(target(state, instance), id);
        *outRequest = id.sequence;
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_submit_finish(LiberaLiveGameHandle game,
    LiberaLiveGameTarget instance, double seconds, uint64_t* outRequest)
{
    if (!outRequest) return LIBERA_INVALID_ARGUMENT;
    return guardedGame(game, [&](LiberaLiveGame& state) -> LiberaResult {
        auto id = liberafx::RequestId{};
        const auto result = state.session->submitFinish(target(state, instance), id, seconds);
        *outRequest = id.sequence;
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_take_completion(LiberaLiveGameHandle game, uint64_t sequence,
    LiberaLiveGameCompletion* out, uint8_t* error, uint64_t errorCapacity, uint64_t* outErrorBytes)
{
    if (!out || out->structSize < sizeof(LiberaLiveGameCompletion) || !outErrorBytes) return LIBERA_INVALID_ARGUMENT;
    return guardedGame(game, [&](LiberaLiveGame& state) -> LiberaResult {
        auto completion = liberafx::host::LiveGameCompletion{};
        const auto result = state.session->takeCompletion(request(state, sequence), completion);
        if (result != liberafx::Result::Ok) return toLiberaResult(result);
        out->result = toLiberaResult(completion.result);
        out->instance = {completion.instance.generation, completion.instance.slot};
        *outErrorBytes = completion.error.size();
        if (error && errorCapacity)
            std::memcpy(error, completion.error.data(),
                static_cast<std::size_t>(std::min<uint64_t>(errorCapacity, completion.error.size())));
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_process(LiberaLiveGameHandle game, uint32_t limit)
{
    return guardedGame(game, [&](LiberaLiveGame& state) -> LiberaResult {
        return toLiberaResult(state.session->process(*state.engine, limit));
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_instance_count(LiberaLiveGameHandle game, uint32_t* outCount)
{
    if (!outCount) return LIBERA_INVALID_ARGUMENT;
    return guardedGame(game, [&](LiberaLiveGame& state) -> LiberaResult {
        state.listed = state.session->list();
        *outCount = static_cast<uint32_t>(state.listed.size());
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_instance(LiberaLiveGameHandle game, uint32_t index,
    LiberaLiveGameInstance* out, uint8_t* label, uint64_t labelCapacity, uint64_t* outLabelBytes)
{
    if (!out || out->structSize < sizeof(LiberaLiveGameInstance)) return LIBERA_INVALID_ARGUMENT;
    return guardedGame(game, [&](LiberaLiveGame& state) -> LiberaResult {
        if (index >= state.listed.size()) return LIBERA_INVALID_ARGUMENT;
        const auto& live = state.listed[index];
        auto* playback = static_cast<CallbackPlayback*>(state.session->find(live.id));
        out->finished = live.finished ? 1u : 0u;
        out->renderCount = live.renderCount;
        out->reserved = 0;
        out->id = {live.id.generation, live.id.slot};
        out->playback = playback ? playback->handle() : 0;
        return outLabelBytes ? copyText(live.label, label, labelCapacity, outLabelBytes) : LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_find(LiberaLiveGameHandle game, LiberaLiveGameTarget instance,
    uint64_t* outPlayback)
{
    if (!outPlayback) return LIBERA_INVALID_ARGUMENT;
    return guardedGame(game, [&](LiberaLiveGame& state) -> LiberaResult {
        auto* playback = static_cast<CallbackPlayback*>(state.session->find(target(state, instance)));
        *outPlayback = playback ? playback->handle() : 0;
        return playback ? LIBERA_OK : LIBERA_NODE_NOT_FOUND;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_attach_debug_draw(LiberaLiveGameHandle game)
{
    return guardedGame(game, [](LiberaLiveGame& state) -> LiberaResult { return toLiberaResult(state.session->attachDebugDraw()); });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_disconnect_debug_draw(LiberaLiveGameHandle game)
{
    return guardedGame(game, [](LiberaLiveGame& state) -> LiberaResult { return toLiberaResult(state.session->disconnectDebugDraw()); });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_close(LiberaLiveGameHandle game)
{
    return guardedGame(game, [](LiberaLiveGame& state) -> LiberaResult { return toLiberaResult(state.session->close()); });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_shutdown(LiberaLiveGameHandle game)
{
    return guardedGame(game, [](LiberaLiveGame& state) -> LiberaResult {
        state.listed.clear();
        return toLiberaResult(state.session->shutdown());
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_endpoint_open(LiberaLiveGameHandle game, const uint8_t* root,
    uint64_t rootLength, const uint8_t* engine, uint64_t engineLength, uint32_t processId)
{
    if (!root || !engine) return LIBERA_INVALID_ARGUMENT;
    return guardedGame(game, [&](LiberaLiveGame& state) -> LiberaResult {
        const auto result = state.endpoint.open(
            std::string_view(reinterpret_cast<const char*>(root), static_cast<std::size_t>(rootLength)),
            std::string_view(reinterpret_cast<const char*>(engine), static_cast<std::size_t>(engineLength)),
            *state.session, processId);
        state.endpointOpen = result == liberafx::Result::Ok;
        return toLiberaResult(result);
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_endpoint_pump(LiberaLiveGameHandle game)
{
    return guardedGame(game, [](LiberaLiveGame& state) -> LiberaResult {
        if (!state.endpointOpen) return LIBERA_NOT_READY;
        state.endpoint.pump(*state.engine);
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_endpoint_close(LiberaLiveGameHandle game)
{
    return guardedGame(game, [](LiberaLiveGame& state) -> LiberaResult {
        state.endpoint.close();
        state.endpointOpen = false;
        return LIBERA_OK;
    });
}

LiberaResult LIBERA_INTEROP_CALL libera_live_game_endpoint_text(LiberaLiveGameHandle game, uint32_t which,
    uint8_t* destination, uint64_t capacity, uint64_t* outByteCount)
{
    return guardedGame(game, [&](LiberaLiveGame& state) -> LiberaResult {
        if (which > 1) return LIBERA_INVALID_ARGUMENT;
        return copyText(which == 0 ? state.endpoint.directory() : state.endpoint.lastError(), destination, capacity,
            outByteCount);
    });
}

} // extern "C"
