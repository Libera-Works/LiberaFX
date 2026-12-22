#pragma once

// #139 Live Game in Core (docs/design/live-game-sessions.md): a development-only session of effects a running game
// exposes to the editor, and the isolated local spool the editor drives it through. Every engine used to carry its
// own copy of both; now the engine implements LiveGameEngine (make a playback from package bytes, end it, count what
// it draws) and Core does the rest: slots and generations, the bounded request queue and byte budget, completions,
// the endpoint descriptor, commands, replay protection, the debug transfer lease and responses.
//
// #141 adds a second operation on the same link: the editor transfers an effect asset and the endpoint registers it in
// Core's process-wide asset override registry (liberafx/engine/Host/LbAssetOverrides.h); the next host the game creates
// from that asset plays it. The engine only answers hasAsset (does the game project have this material / mesh /
// texture) and consults the registry where it creates hosts.
//
// Threads: submit* and takeCompletion may be called from any thread; process, pump, list, the debug calls, close
// and shutdown only on the engine's owner thread (the game thread).

#include "liberafx/engine/Host/LbAssetOverrides.h"
#include "liberafx/engine/Host/LbRuntimeResult.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#ifndef LIBERA_RUNTIME_CORE_API
#define LIBERA_RUNTIME_CORE_API
#endif

namespace liberafx {

// A fresh nonce per session, never an address and never used again after a reconnect.
struct SessionId final {
    std::uint64_t high = 0, low = 0;
};
struct InstanceId final {
    SessionId session{};
    std::uint64_t incarnation = 0, generation = 0;
    std::uint64_t slot = 0;
};
struct RequestId final {
    SessionId session{};
    std::uint64_t incarnation = 0, sequence = 0;
};
enum class ReplacementPolicy : std::uint8_t { PreserveState, Restart };

} // namespace liberafx

namespace liberafx::host {

inline constexpr std::size_t kLbLiveGameMaxPackageBytes = 16u * 1024u * 1024u;
inline constexpr std::size_t kLbLiveGameMaxRequestBytes = 24u * 1024u * 1024u; // request.json, Base64 included
inline constexpr std::uint32_t kLbLiveGameProtocol = 1;

struct LiveGameLimits final {
    std::uint32_t instanceCapacity = 32;               // 1..256
    std::uint32_t requestCapacity = 64;                // 1..1024: pending, processing and unconsumed completions
    std::uint64_t maxOwnedBytes = 64u * 1024u * 1024u; // queued and active package bytes; at least one package
};

// One effect the engine made from package bytes.
class LiveGamePlayback {
public:
    virtual ~LiveGamePlayback() = default;
    virtual auto finish(double seconds) -> Result = 0; // seconds negative: no time limit
    virtual auto finished() const -> bool = 0;
    virtual auto renderCount() const -> std::uint32_t = 0;
    // Drop any preview debug draw it shows (the editor's debug transfer ended).
    virtual void clearDebugDraw() {}
};

// The engine side of a session.
class LiveGameEngine {
public:
    virtual ~LiveGameEngine() = default;
    // False while the engine cannot make playbacks (its owner object is gone): requests complete NotReady.
    virtual auto ready() const -> bool { return true; }
    // Makes and starts a playback, not yet visible. debugDraw false: keep its preview debug draw cleared. On
    // failure return the result and, when useful, an error message; no candidate survives a failure.
    virtual auto create(const std::uint8_t* bytes, std::size_t count, bool debugDraw,
        std::unique_ptr<LiveGamePlayback>& out, std::string& error) -> Result = 0;
    // The playback replaced or joined the session: show it.
    virtual void commit(LiveGamePlayback&) {}
    // #141: true when the game project has the engine asset an asset override references (path as the package
    // names it). An override referencing a missing asset is refused at transfer time. Called on the owner thread
    // from pump, without any Core lock held. The default accepts every asset.
    virtual auto hasAsset(EngineAssetKind, std::string_view /*path*/) -> bool { return true; }
};

struct LiveGameCompletion final {
    RequestId request{};
    InstanceId instance{};
    Result result = Result::Ok;
    std::string error;
};

struct LiveGameInstance final {
    InstanceId id{};
    std::string label;
    bool finished = false;
    std::uint32_t renderCount = 0;
};

class LIBERA_RUNTIME_CORE_API LiveGameSession final {
public:
    // Null when the limits are out of range. The id is a fresh random nonce.
    static auto create(const LiveGameLimits& limits = {}) -> std::unique_ptr<LiveGameSession>;
    ~LiveGameSession();
    LiveGameSession(const LiveGameSession&) = delete;
    auto operator=(const LiveGameSession&) -> LiveGameSession& = delete;

    auto id() const noexcept -> SessionId;

    // Submission is acceptance only: the engine applies requests in order in process(). Bytes are copied.
    auto submitCreate(const std::uint8_t* bytes, std::size_t count, std::string_view label, RequestId& out) -> Result;
    auto submitReplace(InstanceId target, const std::uint8_t* bytes, std::size_t count, ReplacementPolicy policy,
        RequestId& out) -> Result;
    auto submitDestroy(InstanceId target, RequestId& out) -> Result;
    auto submitFinish(InstanceId target, RequestId& out, double seconds = kLbFinishWithoutTime) -> Result;
    // NotReady until the request was applied; each completion is taken once.
    auto takeCompletion(RequestId request, LiveGameCompletion& out) -> Result;

    // Owner thread: applies up to limit pending requests.
    auto process(LiveGameEngine& engine, std::uint32_t limit = 64) -> Result;
    auto list() const -> std::vector<LiveGameInstance>;
    auto find(InstanceId target) const -> LiveGamePlayback*;

    // The editor's debug transfer: new playbacks keep their preview debug draw only while attached.
    auto attachDebugDraw() -> Result;
    auto disconnectDebugDraw() -> Result;

    // Close: NotReady while instances or requests remain. Shutdown completes pending requests NotReady and
    // destroys every playback.
    auto close() -> Result;
    auto shutdown() -> Result;

private:
    LiveGameSession();
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// The isolated local spool (no socket): <root>/<engine in lower case>-<session>/endpoint.json describes the
// session; the editor publishes request.json by atomic rename and reads response.json.
class LIBERA_RUNTIME_CORE_API LiveGameEndpoint final {
public:
    LiveGameEndpoint();
    ~LiveGameEndpoint();
    LiveGameEndpoint(const LiveGameEndpoint&) = delete;
    auto operator=(const LiveGameEndpoint&) -> LiveGameEndpoint& = delete;

    // root: an existing absolute private directory (not a link). engine: the engine definition id ("Unity"); asset
    // overrides must name it (or no engine). overrides: where "asset-override" registers packages (null: the
    // process registry, processAssetOverrides(); tests pass their own).
    auto open(std::string_view root, std::string_view engine, LiveGameSession& session, std::uint32_t processId,
        AssetOverrideRegistry* overrides = nullptr) -> Result;
    // Each frame on the owner thread: processes the session, answers the command that finished, and reads and
    // submits the next one. A malformed command is answered and never stops earlier playback.
    void pump(LiveGameEngine& engine);
    // Removes the descriptor. The session is left to its owner.
    void close();

    auto directory() const -> const std::string&;
    auto lastError() const -> const std::string&;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// "Ok", "InvalidHandle", ... (the names responses carry).
LIBERA_RUNTIME_CORE_API auto resultName(Result result) -> std::string;
// "<generation>:<slot>" in 16 hex digits each, the target text of the protocol.
LIBERA_RUNTIME_CORE_API auto liveGameTarget(InstanceId id) -> std::string;

} // namespace liberafx::host
