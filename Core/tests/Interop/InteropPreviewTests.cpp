// #139: the live preview protocol through the C ABI (liberafx/Live.h).
#include "liberafx/LiberaFX.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

namespace {

void put(std::vector<uint8_t>& out, std::size_t at, const void* value, std::size_t size)
{
    std::memcpy(out.data() + at, value, size);
}

auto frame(uint16_t kind, uint64_t sequence, uint64_t base, double time, double rate, uint32_t flags,
    const std::string& payload) -> std::vector<uint8_t>
{
    auto out = std::vector<uint8_t>(48 + payload.size());
    std::memcpy(out.data(), "LFXP", 4);
    const uint16_t version = 1;
    put(out, 4, &version, 2);
    put(out, 6, &kind, 2);
    put(out, 8, &sequence, 8);
    put(out, 16, &base, 8);
    put(out, 24, &time, 8);
    put(out, 32, &rate, 8);
    put(out, 40, &flags, 4);
    const auto length = static_cast<uint32_t>(payload.size());
    put(out, 44, &length, 4);
    std::memcpy(out.data() + 48, payload.data(), payload.size());
    return out;
}

struct Calls {
    int loads = 0, playbacks = 0, deltas = 0;
    uint32_t playing = 0, updates = 0;
    std::string json;
};

LiberaResult LIBERA_INTEROP_CALL load(void* context, const uint8_t*, uint64_t count, uint32_t playing, double)
{
    auto& calls = *static_cast<Calls*>(context);
    ++calls.loads;
    calls.playing = playing;
    return count ? LIBERA_OK : LIBERA_INVALID_ARGUMENT;
}

LiberaResult LIBERA_INTEROP_CALL playback(void* context, uint32_t playing, double)
{
    auto& calls = *static_cast<Calls*>(context);
    ++calls.playbacks;
    calls.playing = playing;
    return LIBERA_BUSY; // an engine-side failure comes back as is
}

LiberaResult LIBERA_INTEROP_CALL delta(void* context, const char* json, uint64_t length, uint32_t updates)
{
    auto& calls = *static_cast<Calls*>(context);
    ++calls.deltas;
    calls.updates = updates;
    calls.json.assign(json, static_cast<std::size_t>(length));
    return LIBERA_OK;
}

auto decode(const std::vector<uint8_t>& bytes) -> LiberaPreviewFrame
{
    auto out = LiberaPreviewFrame{};
    out.structSize = sizeof(out);
    require(libera_preview_decode_frame(bytes.data(), bytes.size(), &out) == LIBERA_OK);
    return out;
}

} // namespace

int main(int argc, char** argv)
{
    // Frames and the cursor.
    const auto program = frame(1, 5, 0, 0.5, 1, 1, "package");
    auto decoded = decode(program);
    require(decoded.kind == LIBERA_PREVIEW_FRAME_PROGRAM && decoded.sequence == 5 && decoded.payloadLength == 7 &&
        decoded.flags == LIBERA_PREVIEW_FLAG_PLAYING && std::memcmp(decoded.payload, "package", 7) == 0);
    auto bad = program;
    bad[0] = 'X';
    auto out = LiberaPreviewFrame{};
    out.structSize = sizeof(out);
    require(libera_preview_decode_frame(bad.data(), bad.size(), &out) == LIBERA_INVALID_BINARY);
    const auto stray = frame(2, 9, 0, 0, 1, 0, "x"); // playback frames carry no payload
    require(libera_preview_decode_frame(stray.data(), stray.size(), &out) == LIBERA_INVALID_BINARY);

    auto cursor = LiberaPreviewCursorHandle{};
    require(libera_preview_cursor_create(&cursor) == LIBERA_OK && cursor);
    const auto play = frame(2, 6, 5, 1, 1, 0, "");
    auto playFrame = decode(play);
    auto verdict = 9u;
    require(libera_preview_cursor_validate(cursor, &playFrame, &verdict) == LIBERA_OK &&
        verdict == LIBERA_PREVIEW_RESYNC); // no program yet
    require(libera_preview_cursor_commit(cursor, &decoded, &verdict) == LIBERA_OK && verdict == LIBERA_PREVIEW_ACCEPT);
    require(libera_preview_cursor_commit(cursor, &playFrame, &verdict) == LIBERA_OK && verdict == LIBERA_PREVIEW_ACCEPT);
    require(libera_preview_cursor_validate(cursor, &decoded, &verdict) == LIBERA_OK && verdict == LIBERA_PREVIEW_STALE);
    auto sequence = uint64_t{};
    auto hasProgram = 0u;
    require(libera_preview_cursor_state(cursor, &sequence, &hasProgram) == LIBERA_OK && sequence == 6 && hasProgram);
    require(libera_preview_cursor_reset(cursor) == LIBERA_OK);
    require(libera_preview_cursor_state(cursor, &sequence, &hasProgram) == LIBERA_OK && sequence == 0 && !hasProgram);
    require(libera_preview_cursor_release(cursor) == LIBERA_OK);
    require(libera_preview_cursor_release(cursor) == LIBERA_INVALID_HANDLE);

    // Dispatch.
    auto calls = Calls{};
    auto adapter = LiberaPreviewAdapter{};
    adapter.structSize = sizeof(adapter);
    adapter.hasBuiltinSpriteMaterials = 0;
    adapter.loadPackage = load;
    adapter.setPlayback = playback;
    adapter.applyParameterDelta = delta;
    adapter.context = &calls;
    require(libera_preview_dispatch(&decoded, &adapter) == LIBERA_NOT_READY && calls.loads == 0);
    adapter.hasBuiltinSpriteMaterials = 1;
    require(libera_preview_dispatch(&decoded, &adapter) == LIBERA_OK && calls.loads == 1 && calls.playing == 1);
    require(libera_preview_dispatch(&playFrame, &adapter) == LIBERA_BUSY && calls.playbacks == 1);
    const auto json = std::string(
        "{\"type\":\"parameter_delta\",\"sequence\":7,\"updates\":[{\"containerId\":\"00000000-0000-0000-0000-"
        "000000000000\",\"nodeId\":\"11111111-1111-1111-1111-111111111111\",\"inputSlot\":0,\"component\":0,"
        "\"isInt32\":false,\"intValue\":0,\"floatValue\":2.5}]}");
    const auto scene = frame(5, 7, 0, 0, 0, 0, json);
    auto sceneFrame = decode(scene);
    const auto sceneResult = libera_preview_dispatch(&sceneFrame, &adapter);
    std::printf("scene dispatch: %d (%d deltas, %u updates)\n", static_cast<int>(sceneResult), calls.deltas,
        calls.updates);
    require(sceneResult == LIBERA_OK && calls.deltas == 1 && calls.updates == 1 && calls.json == json);
    const auto wrong = frame(5, 8, 0, 0, 0, 0, json); // the JSON says 7
    auto wrongFrame = decode(wrong);
    require(libera_preview_dispatch(&wrongFrame, &adapter) == LIBERA_INVALID_ARGUMENT && calls.deltas == 1);
    const auto control = frame(4, 0, 0, 0, 0, 0, "{\"type\":\"preview_reset\"}");
    auto controlFrame = decode(control);
    require(libera_preview_dispatch(&controlFrame, &adapter) == LIBERA_UNSUPPORTED_BINARY);

    // The clock.
    auto clock = LiberaPreviewClockHandle{};
    auto order = uint32_t{}, behind = uint32_t{};
    auto delta = 0.0;
    require(libera_preview_clock_create(&clock) == LIBERA_OK && clock);
    require(libera_preview_clock_set_time(clock, 0.01) == LIBERA_OK && libera_preview_clock_set_time(clock, 1.0) == LIBERA_OK);
    require(libera_preview_clock_next(clock, 0.0, 0, 0.0, &order, &delta) == LIBERA_OK && order == LIBERA_PREVIEW_CLOCK_STEP && delta == 0.01);
    require(libera_preview_clock_is_behind(clock, 0.01, &behind) == LIBERA_OK && behind == 1);
    require(libera_preview_clock_set_time(clock, 0.0) == LIBERA_OK);
    require(libera_preview_clock_next(clock, 0.01, 1, 0.0, &order, &delta) == LIBERA_OK && order == LIBERA_PREVIEW_CLOCK_RESTART);
    require(libera_preview_clock_next(clock, 0.0, 1, 0.0, &order, &delta) == LIBERA_OK && order == LIBERA_PREVIEW_CLOCK_DONE);
    require(libera_preview_clock_next(clock, 0.0, 0, 0.0, nullptr, &delta) == LIBERA_INVALID_ARGUMENT);
    require(libera_preview_clock_release(clock) == LIBERA_OK && libera_preview_clock_release(clock) == LIBERA_INVALID_HANDLE);
    require(libera_preview_clock_set_time(clock, 1.0) == LIBERA_INVALID_HANDLE);

    // Invitations.
    const auto hex = std::string(64, 'a');
    const auto invitation = "{\"type\":\"liberafx_preview_connection\",\"version\":1,\"host\":\"127.0.0.1\","
        "\"port\":7000,\"accessToken\":\"" + hex + "\",\"certificateFingerprint\":\"" + hex + "\"}";
    auto parsed = LiberaPreviewInvitation{};
    parsed.structSize = sizeof(parsed);
    char message[256];
    require(libera_preview_parse_invitation(invitation.data(), invitation.size(), &parsed, message, sizeof(message)) ==
        LIBERA_OK);
    require(parsed.port == 7000 && std::string(parsed.host) == "127.0.0.1" && std::string(parsed.accessToken) == hex);
    const auto broken = invitation.substr(0, invitation.size() - 1);
    require(libera_preview_parse_invitation(broken.data(), broken.size(), &parsed, message, sizeof(message)) ==
        LIBERA_INVALID_ARGUMENT && message[0] != '\0');

    // Live restart.
    if (argc >= 3) {
        const auto read = [](const char* path) {
            auto file = std::ifstream(path, std::ios::binary);
            require(file.good());
            return std::vector<uint8_t>(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
        };
        const auto simple = read(argv[1]), children = read(argv[2]);
        require(libera_preview_validate_live_restart(simple.data(), simple.size()) == LIBERA_OK);
        require(libera_preview_validate_live_restart(children.data(), children.size()) == LIBERA_UNSUPPORTED_BINARY);
    }
    std::puts("interop preview: ok");
    return 0;
}
