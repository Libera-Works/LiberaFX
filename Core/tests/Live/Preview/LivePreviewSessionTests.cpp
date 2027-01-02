// The live preview library through its C interface, with an engine and an editor that are played here: no socket, no pipe
// except in the last test. The frames are the ones of the editor's CompiledPreviewProtocol.
#include "liberafx/LivePreview.h"

#include "../../TestCheck.h"
#include "PreviewTestData.h"
#include "PreviewTestPipe.h"

#include "Live/Preview/LbPreviewTrust.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

using namespace preview_test;

namespace {

const auto kSignal = std::string{"11223344-5566-7788-99aa-bbccddeeff00"};
const auto kOther = std::string{"00000000-0000-0000-0000-000000000001"};

struct Engine {
    // What the library asked for.
    std::uint64_t socket = 0;
    std::uint64_t openCount = 0;
    std::string address, certificate;
    std::vector<std::string> sent;
    std::vector<std::uint64_t> closed;
    std::vector<std::string> calls; // of the preview, in their order
    // What this engine answers.
    LiberaResult openResult = LIBERA_OK, sendResult = LIBERA_OK, packageResult = LIBERA_OK, playbackResult = LIBERA_OK,
        parameterResult = LIBERA_OK;
    double valueTime = 0;
    std::vector<LiberaLivePreviewCounter> counters;
    std::vector<LiberaLivePreviewGroup> groups;
    std::vector<LiberaLivePreviewBox> boxes;
    std::vector<const char*> reports;
    bool playing = true;
    std::function<void()> onPackage, onOpen;

    LiberaLivePreviewHandle preview = nullptr;

    auto lastCall() const -> std::string { return calls.empty() ? std::string{} : calls.back(); }
    auto status() const -> LiberaLivePreviewStatus
    {
        auto status = LiberaLivePreviewStatus{};
        status.structSize = sizeof(status);
        LIBERAFX_CHECK(libera_live_preview_status(preview, &status) == LIBERA_OK);
        return status;
    }
    void tick(double seconds = 0.016) const { LIBERAFX_CHECK(libera_live_preview_tick(preview, seconds) == LIBERA_OK); }
    auto receive(const std::vector<std::uint8_t>& message, bool text = false) const -> LiberaResult
    {
        return libera_live_preview_socket_received(preview, socket, message.data(), message.size(), text);
    }
    void take(const std::vector<std::uint8_t>& message) const
    {
        LIBERAFX_CHECK(receive(message) == LIBERA_OK);
        tick();
    }
};

auto table(Engine& engine) -> LiberaLivePreviewEngine
{
    auto out = LiberaLivePreviewEngine{};
    out.structSize = sizeof(out);
    out.user = &engine;
    out.open = [](void* user, uint64_t socket, const char* host, uint32_t port, const char* path, const char* certificatePem) {
        auto& self = *static_cast<Engine*>(user);
        self.socket = socket;
        ++self.openCount;
        self.address = std::string{host} + ":" + std::to_string(port) + path;
        self.certificate = certificatePem ? certificatePem : "";
        if (self.onOpen) self.onOpen();
        return self.openResult;
    };
    out.send = [](void* user, uint64_t socket, const char* text, uint64_t length) {
        auto& self = *static_cast<Engine*>(user);
        LIBERAFX_CHECK(socket == self.socket);
        self.sent.emplace_back(text, static_cast<std::size_t>(length));
        return self.sendResult;
    };
    out.close = [](void* user, uint64_t socket) { static_cast<Engine*>(user)->closed.push_back(socket); };
    out.acceptPackage = [](void* user, const uint8_t* bytes, uint64_t count, uint32_t playing, double rate, double time, char* error,
        uint64_t capacity) {
        auto& self = *static_cast<Engine*>(user);
        LIBERAFX_CHECK(error && capacity > 0);
        self.calls.push_back("package " + std::string{reinterpret_cast<const char*>(bytes), static_cast<std::size_t>(count)} +
            (playing ? " playing " : " paused ") + std::to_string(static_cast<int>(rate * 100)) + " " +
            std::to_string(static_cast<int>(time * 100)));
        if (self.onPackage) self.onPackage();
        return self.packageResult;
    };
    out.setPlayback = [](void* user, uint32_t playing, double, double time) {
        auto& self = *static_cast<Engine*>(user);
        self.calls.push_back((playing ? "play " : "pause ") + std::to_string(static_cast<int>(time * 100)));
        return self.playbackResult;
    };
    out.applyParameters = [](void* user, const char*, uint64_t) {
        auto& self = *static_cast<Engine*>(user);
        self.calls.push_back("parameters");
        return self.parameterResult;
    };
    out.reset = [](void* user) { static_cast<Engine*>(user)->calls.push_back("reset"); };
    out.ended = [](void* user) { static_cast<Engine*>(user)->calls.push_back("ended"); };
    out.setInstances = [](void* user, const double* matrices, uint32_t count) {
        LIBERAFX_CHECK(matrices[15] == 1);
        static_cast<Engine*>(user)->calls.push_back("instances " + std::to_string(count));
        return static_cast<LiberaResult>(LIBERA_OK);
    };
    out.setQuality = [](void* user, int32_t tier) { static_cast<Engine*>(user)->calls.push_back("quality " + std::to_string(tier)); };
    out.setLodDistance = [](void* user, double metres) {
        static_cast<Engine*>(user)->calls.push_back("distance " + std::to_string(static_cast<int>(metres)));
    };
    out.sendSignals = [](void* user, const uint8_t* ids, uint32_t count, double) {
        LIBERAFX_CHECK(ids[0] == 0x11 && ids[15] == 0);
        static_cast<Engine*>(user)->calls.push_back("signals " + std::to_string(count));
    };
    out.compileError = [](void* user, const char* text, uint64_t length) {
        static_cast<Engine*>(user)->calls.push_back("error " + std::string{text, static_cast<std::size_t>(length)});
    };
    out.readValues = [](void* user, const uint8_t*, uint32_t count, double* time, LiberaLivePreviewValue* values) {
        *time = static_cast<Engine*>(user)->valueTime;
        values[0].componentCount = 2;
        values[0].components[0] = 0.5;
        values[0].components[1] = -3;
        if (count > 1) LIBERAFX_CHECK(values[1].componentCount == 0);
    };
    out.readStatistics = [](void* user, LiberaLivePreviewStatistics* statistics) {
        auto& self = *static_cast<Engine*>(user);
        statistics->playing = self.playing;
        statistics->signalValuesPerFrame = 256;
        statistics->counters = self.counters.data();
        statistics->counterCount = static_cast<std::uint32_t>(self.counters.size());
        statistics->groups = self.groups.data();
        statistics->groupCount = static_cast<std::uint32_t>(self.groups.size());
        statistics->boxes = self.boxes.data();
        statistics->boxCount = static_cast<std::uint32_t>(self.boxes.size());
        statistics->reports = self.reports.data();
        statistics->reportCount = static_cast<std::uint32_t>(self.reports.size());
    };
    out.answerRequest = [](void* user, const char* json, uint64_t length) {
        static_cast<Engine*>(user)->calls.push_back("request " + std::string{json, static_cast<std::size_t>(length)});
    };
    return out;
}

auto settings(std::uint32_t flags = 0) -> LiberaLivePreviewSettings
{
    static const char* const capabilities[] = {"values", "assets"};
    auto out = LiberaLivePreviewSettings{};
    out.structSize = sizeof(out);
    out.flags = flags;
    out.engine = "Test";
    out.previewCapability = "testPackagePreview";
    out.capabilities = capabilities;
    out.capabilityCount = 2;
    out.viewerName = "A \"quoted\"\nname";
    return out;
}

struct Preview {
    explicit Preview(std::uint32_t flags = 0)
    {
        const auto callbacks = table(engine);
        const auto values = settings(flags);
        LIBERAFX_CHECK(libera_live_preview_create(&values, &callbacks, &engine.preview) == LIBERA_OK);
    }
    ~Preview() { libera_live_preview_destroy(engine.preview); }
    Preview(const Preview&) = delete;
    Preview& operator=(const Preview&) = delete;

    auto invite(const std::string& text, const char* pem = nullptr) -> LiberaResult
    {
        return libera_live_preview_connect_invitation(engine.preview, text.data(), text.size(), pem);
    }
    /// The engine's socket does what it should: the certificate, the token, then it is open.
    void open(const std::string& pem = certificate)
    {
        auto der = std::vector<std::uint8_t>{};
        LIBERAFX_CHECK(liberafx::livepreview::readPreviewCertificate(pem, der));
        char out[65];
        LIBERAFX_CHECK(libera_live_preview_check_certificate(engine.preview, engine.socket, der.data(), der.size(), out) == LIBERA_OK);
        LIBERAFX_CHECK(out == token);
        LIBERAFX_CHECK(libera_live_preview_socket_opened(engine.preview, engine.socket) == LIBERA_OK);
        engine.tick();
    }
    void connect()
    {
        LIBERAFX_CHECK(invite(invitation()) == LIBERA_OK);
        open();
        LIBERAFX_CHECK(engine.status().state == LIBERA_LIVE_PREVIEW_CONNECTED && engine.sent.size() == 1);
    }

    Engine engine;
};

auto frame(std::uint16_t kind, std::uint64_t sequence, std::uint64_t base, const std::string& payload, double time = 0, double rate = 0,
    std::uint32_t flags = 0) -> std::vector<std::uint8_t>
{
    auto out = std::vector<std::uint8_t>{'L', 'F', 'X', 'P'};
    const auto add = [&out](std::uint64_t value, int size) {
        for (auto index = 0; index < size; ++index) out.push_back(static_cast<std::uint8_t>(value >> (8 * index)));
    };
    const auto bits = [](double value) { auto result = std::uint64_t{}; std::memcpy(&result, &value, 8); return result; };
    add(1, 2);
    add(kind, 2);
    add(sequence, 8);
    add(base, 8);
    add(bits(time), 8);
    add(bits(rate), 8);
    add(flags, 4);
    add(payload.size(), 4);
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}
auto program(std::uint64_t sequence, const std::string& bytes = "bytes") { return frame(1, sequence, 0, bytes, 0.25, 2, 1); }
auto playback(std::uint64_t sequence, std::uint64_t base) { return frame(2, sequence, base, "", 0.5, 1, 0); }
auto control(const std::string& json) { return frame(4, 0, 0, json); }
auto request(const std::string& json) { return frame(5, 0, 0, json); }

void connecting()
{
    auto preview = Preview{};
    auto& engine = preview.engine;
    LIBERAFX_CHECK(engine.status().state == LIBERA_LIVE_PREVIEW_DISCONNECTED);
    LIBERAFX_CHECK(preview.invite("{}") == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(engine.status().problem == LIBERA_LIVE_PREVIEW_BAD_INVITATION && engine.openCount == 0);

    LIBERAFX_CHECK(preview.invite(invitation(fingerprint, "localhost")) == LIBERA_OK);
    LIBERAFX_CHECK(engine.address == "127.0.0.1:8766/preview?protocol=3&testPackagePreview=1" && engine.certificate.empty());
    LIBERAFX_CHECK(engine.status().state == LIBERA_LIVE_PREVIEW_CONNECTING && engine.sent.empty());
    preview.open();
    LIBERAFX_CHECK(engine.sent.size() == 1 && engine.sent[0] ==
        "{\"type\":\"hello\",\"engine\":\"Test\",\"role\":\"editor\",\"version\":1,\"capabilities\":[\"testPackagePreview\",\"values\","
        "\"assets\"],\"viewerName\":\"A \\\"quoted\\\"\\u000aname\"}");

    // Words of an older connection change nothing.
    const auto old = engine.socket;
    LIBERAFX_CHECK(preview.invite(invitation(fingerprint, "192.168.0.2")) == LIBERA_OK);
    LIBERAFX_CHECK(engine.address.rfind("192.168.0.2:", 0) == 0 && engine.closed == std::vector<std::uint64_t>{old});
    LIBERAFX_CHECK(engine.lastCall() == "ended" && engine.socket != old);
    LIBERAFX_CHECK(libera_live_preview_socket_closed(engine.preview, old) == LIBERA_INVALID_HANDLE);
    LIBERAFX_CHECK(libera_live_preview_socket_opened(engine.preview, old) == LIBERA_INVALID_HANDLE);
    char out[65];
    LIBERAFX_CHECK(libera_live_preview_check_certificate(engine.preview, old, nullptr, 0, out) == LIBERA_INVALID_HANDLE && !out[0]);

    // An editor that was never reached is not tried again; one that says nothing is given up.
    engine.tick(9);
    LIBERAFX_CHECK(engine.status().state == LIBERA_LIVE_PREVIEW_CONNECTING);
    engine.tick(2);
    LIBERAFX_CHECK(engine.status().state == LIBERA_LIVE_PREVIEW_DISCONNECTED &&
        engine.status().problem == LIBERA_LIVE_PREVIEW_COULD_NOT_CONNECT);
    engine.openResult = LIBERA_INTERNAL_ERROR;
    LIBERAFX_CHECK(preview.invite(invitation()) == LIBERA_OK);
    LIBERAFX_CHECK(engine.status().problem == LIBERA_LIVE_PREVIEW_COULD_NOT_CONNECT);
}

void certificates()
{
    char out[65];
    const auto refused = [](Engine& engine) {
        engine.tick();
        LIBERAFX_CHECK(engine.status().state == LIBERA_LIVE_PREVIEW_DISCONNECTED &&
            engine.status().problem == LIBERA_LIVE_PREVIEW_WRONG_CERTIFICATE);
        LIBERAFX_CHECK(engine.sent.empty() && engine.closed.size() == engine.openCount);
        engine.tick(60);
        LIBERAFX_CHECK(engine.closed.size() == engine.openCount); // not tried again
    };
    {
        auto preview = Preview{};
        LIBERAFX_CHECK(preview.invite(invitation()) == LIBERA_OK);
        auto der = std::vector<std::uint8_t>{};
        LIBERAFX_CHECK(liberafx::livepreview::readPreviewCertificate(otherCertificate, der));
        std::memset(out, 'x', sizeof(out));
        LIBERAFX_CHECK(libera_live_preview_check_certificate(preview.engine.preview, preview.engine.socket, der.data(), der.size(), out) ==
            LIBERA_INVALID_ARGUMENT);
        LIBERAFX_CHECK(!out[0]);
        LIBERAFX_CHECK(libera_live_preview_socket_opened(preview.engine.preview, preview.engine.socket) == LIBERA_INVALID_ARGUMENT);
        refused(preview.engine);
    }
    {
        auto preview = Preview{}; // an engine that forgets the check
        LIBERAFX_CHECK(preview.invite(invitation()) == LIBERA_OK);
        LIBERAFX_CHECK(libera_live_preview_socket_opened(preview.engine.preview, preview.engine.socket) == LIBERA_INVALID_ARGUMENT);
        refused(preview.engine);
    }
    {
        // An engine that cannot look at the certificate, as Godot: the text is checked before anything is opened.
        auto preview = Preview{LIBERA_LIVE_PREVIEW_NEEDS_CERTIFICATE | LIBERA_LIVE_PREVIEW_THIS_COMPUTER_ONLY};
        auto& engine = preview.engine;
        const auto two = certificate + otherCertificate;
        for (const auto* pem : {static_cast<const char*>(nullptr), "", otherCertificate.c_str(), two.c_str()})
        {
            LIBERAFX_CHECK(preview.invite(invitation(), pem) == LIBERA_INVALID_ARGUMENT);
            LIBERAFX_CHECK(engine.status().problem == LIBERA_LIVE_PREVIEW_WRONG_CERTIFICATE && engine.openCount == 0);
        }
        LIBERAFX_CHECK(preview.invite(invitation(fingerprint, "192.168.0.2"), certificate.c_str()) == LIBERA_INVALID_ARGUMENT);
        LIBERAFX_CHECK(engine.status().problem == LIBERA_LIVE_PREVIEW_OTHER_COMPUTER && engine.openCount == 0);
        LIBERAFX_CHECK(preview.invite(invitation(), certificate.c_str()) == LIBERA_OK && engine.certificate == certificate);
        LIBERAFX_CHECK(libera_live_preview_check_certificate(engine.preview, engine.socket,
            reinterpret_cast<const std::uint8_t*>(engine.certificate.data()), engine.certificate.size(), out) == LIBERA_OK);
        LIBERAFX_CHECK(out == token);
    }
}

void packages()
{
    auto preview = Preview{};
    auto& engine = preview.engine;
    preview.connect();
    // Playback before any package: asks for one, once.
    engine.take(playback(5, 4));
    engine.take(playback(6, 5));
    LIBERAFX_CHECK(engine.sent.size() == 2 && engine.sent[1] == "{\"type\":\"resync\"}" && engine.calls.empty());
    engine.take(program(7));
    LIBERAFX_CHECK(engine.lastCall() == "package bytes playing 200 25");
    LIBERAFX_CHECK(engine.sent.back() == "{\"type\":\"package_preview_ack\",\"programSequence\":7}");
    LIBERAFX_CHECK(engine.status().programSequence == 7 && engine.status().messageSequence == 7);
    engine.take(playback(8, 7));
    LIBERAFX_CHECK(engine.lastCall() == "pause 50");
    const auto calls = engine.calls.size();
    engine.take(playback(6, 5)); // old
    LIBERAFX_CHECK(engine.calls.size() == calls);
    engine.take(frame(3, 9, 0, "no such node"));
    LIBERAFX_CHECK(engine.lastCall() == "error no such node" && engine.status().state == LIBERA_LIVE_PREVIEW_CONNECTED);

    const auto delta = [](int sequence) {
        return "{\"type\":\"parameter_delta\",\"sequence\":" + std::to_string(sequence) + ",\"updates\":[{\"containerId\":\"00000000-0000-0000-0000-000000000000\",\"nodeId\":\"" + kSignal +
            "\",\"inputSlot\":2,\"component\":1,\"isInt32\":false,\"intValue\":0,\"floatValue\":42.5}]}";
    };
    engine.take(program(20));
    engine.take(frame(5, 21, 0, delta(21)));
    LIBERAFX_CHECK(engine.lastCall() == "parameters");
    engine.take(playback(22, 21)); // builds on the delta
    LIBERAFX_CHECK(engine.lastCall() == "pause 50");
    engine.take(frame(5, 23, 0, delta(99))); // not the number of its frame: the engine never sees it
    LIBERAFX_CHECK(engine.lastCall() == "pause 50" && engine.sent.back() == "{\"type\":\"resync\"}");

    // A package the engine cannot play: its report at once, no acknowledgement, and the connection stays.
    static const char* const report = "{\"failure\":{\"node\":1},\"signals\":[]}";
    engine.reports = {report};
    engine.packageResult = LIBERA_NOT_READY;
    engine.sent.clear();
    engine.take(program(30));
    LIBERAFX_CHECK(engine.sent.size() == 1 && engine.status().messageSequence == 30 && engine.sent[0].find("\"programSequence\":30") != std::string::npos &&
        engine.sent[0].find(std::string{"\"effects\":["} + report + "]") != std::string::npos);
    engine.take(playback(31, 30));
    LIBERAFX_CHECK(engine.sent.size() == 1 && engine.lastCall().rfind("package", 0) == 0);
    engine.packageResult = LIBERA_OK;
    engine.reports.clear();
    engine.take(program(32));
    LIBERAFX_CHECK(engine.status().programSequence == 32);

    // Another effect starts its own numbers.
    engine.take(control("{\"type\":\"preview_reset\"}"));
    LIBERAFX_CHECK(engine.lastCall() == "reset" && engine.status().programSequence == 0 && engine.status().messageSequence == 0);
    engine.take(program(1));
    LIBERAFX_CHECK(engine.status().programSequence == 1);

    // The engine ends it in the middle of a package.
    engine.onPackage = [&] { LIBERAFX_CHECK(libera_live_preview_tick(engine.preview, 0) == LIBERA_BUSY);
        LIBERAFX_CHECK(libera_live_preview_disconnect(engine.preview) == LIBERA_OK); };
    engine.sent.clear();
    engine.take(program(2));
    LIBERAFX_CHECK(engine.sent.empty() && engine.lastCall() == "ended" && engine.status().state == LIBERA_LIVE_PREVIEW_DISCONNECTED);
}

void controls()
{
    auto preview = Preview{};
    auto& engine = preview.engine;
    preview.connect();
    const auto identity = std::string{"1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1"};
    engine.take(control("{\"type\":\"preview_motion\",\"matrices\":[" + identity + "," + identity + "]}"));
    LIBERAFX_CHECK(engine.lastCall() == "instances 2");
    engine.take(control("{\"type\":\"preview_quality\",\"tier\":-1}"));
    LIBERAFX_CHECK(engine.lastCall() == "quality -1");
    engine.take(control("{\"type\":\"preview_lod_distance\",\"distance\":12.5}"));
    LIBERAFX_CHECK(engine.lastCall() == "distance 12");
    engine.take(control("{\"type\":\"something_new\",\"value\":1}"));
    LIBERAFX_CHECK(engine.calls.size() == 3);

    // Signals: without a package nothing hears them; with numbers none comes twice and none is lost.
    const auto plain = "{\"type\":\"test_preview_signals\",\"requests\":[{\"nodeId\":\"" + kSignal + "\"}]}";
    engine.take(control(plain));
    LIBERAFX_CHECK(engine.calls.size() == 3);
    engine.take(program(10));
    engine.take(control(plain));
    LIBERAFX_CHECK(engine.lastCall() == "signals 1");
    const auto numbered = [](int sequence, int base) {
        return control("{\"type\":\"godot_preview_signals\",\"sequence\":\"" + std::to_string(sequence) + "\",\"timeSeconds\":1.5,"
            "\"baseSequence\":\"" + std::to_string(base) + "\",\"requests\":[{\"sequence\":\"" + std::to_string(base + 1) +
            "\",\"nodeId\":\"" + kSignal + "\"},{\"sequence\":\"" + std::to_string(base + 2) + "\",\"nodeId\":\"" + kSignal + "\"}]}");
    };
    engine.take(numbered(11, 3));
    LIBERAFX_CHECK(engine.lastCall() == "signals 2");
    const auto calls = engine.calls.size();
    engine.take(numbered(9, 5)); // older than the package
    LIBERAFX_CHECK(engine.calls.size() == calls && engine.sent.back() != "{\"type\":\"resync\"}");
    engine.take(numbered(12, 7)); // two are missing
    LIBERAFX_CHECK(engine.calls.size() == calls && engine.sent.back() == "{\"type\":\"resync\"}");

    // A known message with a wrong value ends the connection, and it is not tried again.
    for (const auto& bad : {std::string{"no json"}, std::string{"{\"type\":\"preview_quality\",\"tier\":5}"},
             std::string{"{\"type\":\"preview_quality\",\"tier\":1.5}"}, std::string{"{\"type\":\"preview_lod_distance\",\"distance\":-2}"},
             std::string{"{\"type\":\"preview_motion\",\"matrices\":[1,2,3]}"},
             "{\"type\":\"preview_motion\",\"matrices\":[1001" + identity.substr(1) + "]}",
             "{\"type\":\"preview_motion\",\"matrices\":[" + identity.substr(0, identity.size() - 1) + "2]}",
             std::string{"{\"type\":\"watch_values\",\"nodeIds\":[\"x\"]}"}, std::string{"{\"type\":\"preview_signals\",\"requests\":[]}"}})
    {
        auto strict = Preview{};
        strict.connect();
        strict.engine.take(control(bad));
        LIBERAFX_CHECK(strict.engine.status().state == LIBERA_LIVE_PREVIEW_DISCONNECTED &&
            strict.engine.status().problem == LIBERA_LIVE_PREVIEW_BAD_MESSAGE && strict.engine.lastCall() == "ended");
    }
}

void rules()
{
    const auto ends = [](const std::vector<std::uint8_t>& message, bool text, LiberaResult result) {
        auto preview = Preview{};
        preview.connect();
        LIBERAFX_CHECK(preview.engine.receive(message, text) == result);
        preview.engine.tick();
        LIBERAFX_CHECK(preview.engine.status().problem == LIBERA_LIVE_PREVIEW_BAD_MESSAGE);
    };
    ends({'{', '}'}, true, LIBERA_INVALID_ARGUMENT);
    ends(std::vector<std::uint8_t>(LIBERA_LIVE_PREVIEW_MAXIMUM_MESSAGE + 1), false, LIBERA_INVALID_ARGUMENT);
    // #647: a package of any size up to the limit comes in pieces, so no engine reserves memory for the largest one.
    {
        const auto package = std::string(20u << 20, 'x');
        const auto whole = frame(1, 1, 0, package);
        const auto piece = [&](std::size_t index) {
            const auto from = index * LIBERA_LIVE_PREVIEW_MAXIMUM_MESSAGE;
            return std::vector<std::uint8_t>(whole.begin() + from,
                whole.begin() + std::min<std::size_t>(from + LIBERA_LIVE_PREVIEW_MAXIMUM_MESSAGE, whole.size()));
        };
        auto large = Preview{};
        large.connect();
        const auto calls = large.engine.calls.size();
        for (auto index = std::size_t{0}; index < 20; ++index)
        {
            LIBERAFX_CHECK(large.engine.receive(piece(index)) == LIBERA_OK);
            large.engine.tick();
            LIBERAFX_CHECK(large.engine.calls.size() == calls); // nothing of an unfinished one reaches the engine
        }
        LIBERAFX_CHECK(large.engine.receive(piece(20)) == LIBERA_OK);
        large.engine.take(playback(2, 1));
        LIBERAFX_CHECK(large.engine.calls.size() == calls + 2);
        LIBERAFX_CHECK(large.engine.status().state == LIBERA_LIVE_PREVIEW_CONNECTED);

        // A piece that is not full does not stand in the middle, and nothing comes between two pieces.
        for (const auto& wrong : {playback(2, 1), piece(20)})
        {
            auto broken = Preview{};
            broken.connect();
            LIBERAFX_CHECK(broken.engine.receive(piece(0)) == LIBERA_OK);
            LIBERAFX_CHECK(broken.engine.receive(wrong) == LIBERA_INVALID_ARGUMENT);
            broken.engine.tick();
            LIBERAFX_CHECK(broken.engine.status().problem == LIBERA_LIVE_PREVIEW_BAD_MESSAGE);
        }
        // More than the limit is refused with the first piece, before any memory is taken for it.
        auto tooLarge = piece(0);
        tooLarge[47] = 0x7f;
        ends(tooLarge, false, LIBERA_INVALID_ARGUMENT);
        ends(std::vector<std::uint8_t>(whole.begin(), whole.begin() + 1000), false, LIBERA_INVALID_ARGUMENT);
    }
    ends({1, 2, 3}, false, LIBERA_OK);
    ends({}, false, LIBERA_OK);
    ends(frame(1, 1, 0, "bytes", -1), false, LIBERA_OK);

    // A full queue refuses, and nothing is lost or changes its place.
    auto preview = Preview{};
    auto& engine = preview.engine;
    preview.connect();
    LIBERAFX_CHECK(engine.receive(program(1)) == LIBERA_OK);
    for (auto index = 1u; index < 64; ++index) LIBERAFX_CHECK(engine.receive(playback(index + 1, index)) == LIBERA_OK);
    LIBERAFX_CHECK(engine.receive(playback(65, 64)) == LIBERA_BUSY);
    engine.tick();
    LIBERAFX_CHECK(engine.calls.size() == 8);
    LIBERAFX_CHECK(engine.receive(playback(65, 64)) == LIBERA_OK);
    // What arrived before the end still counts.
    LIBERAFX_CHECK(libera_live_preview_socket_closed(engine.preview, engine.socket) == LIBERA_OK);
    for (auto index = 0; index < 8; ++index) engine.tick();
    LIBERAFX_CHECK(engine.calls.size() == 65 && engine.status().state == LIBERA_LIVE_PREVIEW_RECONNECTING);
}

void requests()
{
    auto preview = Preview{};
    auto& engine = preview.engine;
    preview.connect();
    const auto question = std::string{"{\"type\":\"asset_catalog\",\"requestId\":\"7\"}"};
    engine.take(request(question));
    LIBERAFX_CHECK(engine.lastCall() == "request " + question);
    LIBERAFX_CHECK(libera_live_preview_send(engine.preview, "{}", 2) == LIBERA_OK && engine.sent.back() == "{}");

    engine.take(request("{\"type\":\"reconnect\",\"requestId\":\"7\"}"));
    LIBERAFX_CHECK(engine.sent.back() ==
        "{\"type\":\"asset_result\",\"requestId\":\"\",\"operation\":\"reconnect\",\"error\":\"Invalid reconnect request UUID.\"}");
    engine.tick(1);
    LIBERAFX_CHECK(engine.openCount == 1);
    engine.take(request("{\"type\":\"reconnect\",\"requestId\":\"" + kOther + "\"}"));
    LIBERAFX_CHECK(engine.sent.back() ==
        "{\"type\":\"asset_result\",\"requestId\":\"" + kOther + "\",\"operation\":\"reconnect\",\"error\":null}");
    LIBERAFX_CHECK(engine.openCount == 1);
    engine.tick(0.2);
    LIBERAFX_CHECK(engine.openCount == 2 && engine.closed.size() == 1);
    preview.open();
    LIBERAFX_CHECK(engine.status().state == LIBERA_LIVE_PREVIEW_CONNECTED);
}

void feedback()
{
    auto preview = Preview{};
    auto& engine = preview.engine;
    preview.connect();
    engine.take(control("{\"type\":\"watch_values\",\"nodeIds\":[\"" + kSignal + "\",\"" + kOther + "\"]}"));
    engine.take(program(4));
    const auto values = std::string{"{\"type\":\"values\",\"programSequence\":4,\"evaluationTime\":0,\"values\":[{\"nodeId\":\""} + kSignal +
        "\",\"components\":[0.5,-3]}]}";
    LIBERAFX_CHECK(engine.sent.back() == values);
    auto count = engine.sent.size();
    engine.tick(0.1);
    LIBERAFX_CHECK(engine.sent.size() == count);
    engine.valueTime = 0.25; // the effect moved on
    engine.tick(0.01);
    LIBERAFX_CHECK(engine.sent.size() == count + 1 && engine.sent.back().find("\"evaluationTime\":0.25,") != std::string::npos);
    engine.take(control("{\"type\":\"watch_values\",\"nodeIds\":[]}"));
    count = engine.sent.size();

    // Statistics: quiet while nothing happened, then once a second and only when they changed.
    engine.tick(2);
    LIBERAFX_CHECK(engine.sent.size() == count);
    engine.counters = {{"signalValueRejects", 2}, {"births", 0}, {"signalValueRejects", 3}, {"aCounter", 18446744073709551615u}};
    engine.groups = {{kOther.c_str(), "Sparks", 1, 10, 0, 0}, {kOther.c_str(), "Sparks", 4, 10, 0, 0}, {kOther.c_str(), "Sparks", 1, 10, 1, 0}};
    engine.boxes = {{kSignal.c_str(), "Sprite", 1, 0, {0, -0.00001, 1.00004}, {1, 2, 3}, {0, 0, 0}, {0.1, 0, 0}}};
    engine.tick(2);
    LIBERAFX_CHECK(engine.sent.size() == count + 1);
    LIBERAFX_CHECK(engine.sent.back() == "{\"type\":\"statistics\",\"programSequence\":4,\"counters\":{\"aCounter\":18446744073709551615,"
        "\"signalValueRejects\":5},\"limits\":{\"signalValuesPerFrame\":256},\"groups\":[{\"id\":\"" + kOther +
        "\",\"name\":\"Sparks\",\"rejected\":5,\"limit\":10,\"memory\":false},{\"id\":\"" + kOther +
        "\",\"name\":\"Sparks\",\"rejected\":1,\"limit\":10,\"memory\":true}],\"boxes\":[{\"node\":\"" + kSignal +
        "\",\"renderer\":\"Sprite\",\"camera\":true,\"min\":[0,0,1],\"max\":[1,2,3],\"nearMin\":[0,0,0],\"nearMax\":[0.10000000000000001,0,0]}]}");
    engine.tick(2);
    LIBERAFX_CHECK(engine.sent.size() == count + 1);
    engine.counters.clear();
    engine.groups.clear();
    engine.boxes.clear();
    engine.tick(0.5);
    LIBERAFX_CHECK(engine.sent.size() == count + 1);
    engine.tick(0.6);
    LIBERAFX_CHECK(engine.sent.size() == count + 2); // back to nothing is news too

    // An effect that stops while it plays does not wait for its second.
    LIBERAFX_CHECK(libera_live_preview_effect_stopped(engine.preview) == LIBERA_OK && engine.sent.size() == count + 2);
    engine.reports = {"{\"signals\":[]}", "{\"failure\":{}}"};
    LIBERAFX_CHECK(libera_live_preview_effect_stopped(engine.preview) == LIBERA_OK);
    LIBERAFX_CHECK(engine.sent.back().find(",\"effects\":[{\"failure\":{}}]}") != std::string::npos);
}

void lostConnections()
{
    auto preview = Preview{};
    auto& engine = preview.engine;
    preview.connect();
    engine.take(program(1));
    const auto drop = [&] {
        LIBERAFX_CHECK(libera_live_preview_socket_closed(engine.preview, engine.socket) == LIBERA_OK);
        engine.tick(0);
    };
    drop();
    // Growing pauses, then an end. The effect plays on meanwhile.
    for (const auto pause : {1, 2, 4, 8, 16})
    {
        const auto status = engine.status();
        LIBERAFX_CHECK(status.state == LIBERA_LIVE_PREVIEW_RECONNECTING && status.problem == LIBERA_LIVE_PREVIEW_CONNECTION_LOST);
        LIBERAFX_CHECK(status.secondsToAttempt == pause && status.attemptCount == 5);
        LIBERAFX_CHECK(engine.lastCall().rfind("package", 0) == 0);
        const auto opens = engine.openCount;
        engine.tick(pause - 0.5);
        LIBERAFX_CHECK(engine.openCount == opens);
        engine.tick(0.6);
        LIBERAFX_CHECK(engine.openCount == opens + 1 && engine.status().state == LIBERA_LIVE_PREVIEW_CONNECTING);
        drop();
    }
    LIBERAFX_CHECK(engine.status().state == LIBERA_LIVE_PREVIEW_DISCONNECTED && engine.lastCall() == "ended");
    LIBERAFX_CHECK(engine.status().problem == LIBERA_LIVE_PREVIEW_CONNECTION_LOST);

    // It comes back: every check again, the hello again, and a new package starts the pauses from the beginning.
    engine.sent.clear();
    LIBERAFX_CHECK(preview.invite(invitation()) == LIBERA_OK);
    preview.open();
    drop();
    engine.tick(1);
    preview.open();
    LIBERAFX_CHECK(engine.status().state == LIBERA_LIVE_PREVIEW_CONNECTED && engine.sent.back().find("\"hello\"") != std::string::npos);
    drop(); // before a package: the pauses go on growing
    LIBERAFX_CHECK(engine.status().secondsToAttempt == 2);
    engine.tick(2);
    preview.open();
    engine.take(program(1));
    LIBERAFX_CHECK(engine.status().programSequence == 1);
    // A socket that does not take our text is lost too.
    engine.sendResult = LIBERA_BUSY;
    LIBERAFX_CHECK(libera_live_preview_send(engine.preview, "{}", 2) == LIBERA_NOT_READY);
    engine.tick();
    engine.sendResult = LIBERA_OK;
    LIBERAFX_CHECK(engine.status().secondsToAttempt == 1);
    // Someone else answers there now.
    engine.tick(1);
    auto der = std::vector<std::uint8_t>{};
    LIBERAFX_CHECK(liberafx::livepreview::readPreviewCertificate(otherCertificate, der));
    char out[65];
    LIBERAFX_CHECK(libera_live_preview_check_certificate(engine.preview, engine.socket, der.data(), der.size(), out) != LIBERA_OK);
    engine.tick();
    LIBERAFX_CHECK(engine.status().problem == LIBERA_LIVE_PREVIEW_WRONG_CERTIFICATE &&
        engine.status().state == LIBERA_LIVE_PREVIEW_DISCONNECTED);

    // The user's word is the last one, connected or between two attempts.
    for (const auto waiting : {false, true})
    {
        LIBERAFX_CHECK(preview.invite(invitation()) == LIBERA_OK);
        preview.open();
        if (waiting) drop();
        LIBERAFX_CHECK(libera_live_preview_disconnect(engine.preview) == LIBERA_OK);
        const auto opens = engine.openCount;
        LIBERAFX_CHECK(libera_live_preview_socket_closed(engine.preview, engine.socket) == LIBERA_INVALID_HANDLE);
        for (auto index = 0; index < 10; ++index) engine.tick(10);
        LIBERAFX_CHECK(engine.openCount == opens && engine.status().state == LIBERA_LIVE_PREVIEW_DISCONNECTED &&
            engine.status().problem == LIBERA_LIVE_PREVIEW_NO_PROBLEM);
    }
}

#if defined(_WIN32)
// The editor of this PC, through its pipe: found, lost, and asked again before each attempt.
void throughThePipe()
{
    const auto name = "LiberaFX.Preview." + std::to_string(GetCurrentProcessId());
    auto preview = Preview{LIBERA_LIVE_PREVIEW_NEEDS_CERTIFICATE};
    auto& engine = preview.engine;
    const auto until = [&](std::uint32_t state) {
        for (auto count = 0; engine.status().state != state; ++count)
        {
            LIBERAFX_CHECK(count < 30000);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            engine.tick(0);
        }
    };
    const auto drop = [&] {
        LIBERAFX_CHECK(libera_live_preview_socket_closed(engine.preview, engine.socket) == LIBERA_OK);
        engine.tick(0);
        LIBERAFX_CHECK(engine.status().state == LIBERA_LIVE_PREVIEW_RECONNECTING);
    };
    {
        const auto editor = PreviewTestPipe(name, invitation() + "\n", certificate);
        LIBERAFX_CHECK(libera_live_preview_discover(engine.preview, name.c_str()) == LIBERA_OK);
        until(LIBERA_LIVE_PREVIEW_CONNECTING);
        LIBERAFX_CHECK(engine.certificate == certificate && editor.questions() == 2);
        preview.open();
        drop();
        engine.tick(1);
        until(LIBERA_LIVE_PREVIEW_CONNECTING);
        LIBERAFX_CHECK(editor.questions() == 4 && engine.openCount == 2);
        preview.open();
        drop();
    }
    // Its pipe is gone: no attempt to connect, only the next pause.
    engine.tick(2);
    for (auto count = 0; engine.status().secondsToAttempt == 0; ++count)
    {
        LIBERAFX_CHECK(count < 30000);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        engine.tick(0);
    }
    LIBERAFX_CHECK(engine.openCount == 2 && engine.status().secondsToAttempt == 4);
    // Another editor under the same name: the end.
    const auto other = PreviewTestPipe(name, invitation(otherFingerprint) + "\n", otherCertificate);
    engine.tick(4);
    until(LIBERA_LIVE_PREVIEW_DISCONNECTED);
    LIBERAFX_CHECK(engine.openCount == 2 && other.questions() == 2 && engine.status().problem == LIBERA_LIVE_PREVIEW_CONNECTION_LOST);
}
#endif

void arguments()
{
    auto engine = Engine{};
    auto callbacks = table(engine);
    auto values = settings();
    auto handle = LiberaLivePreviewHandle{};
    LIBERAFX_CHECK(libera_live_preview_create(nullptr, &callbacks, &handle) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_live_preview_create(&values, nullptr, &handle) == LIBERA_INVALID_ARGUMENT);
    values.previewCapability = "a&b=1";
    LIBERAFX_CHECK(libera_live_preview_create(&values, &callbacks, &handle) == LIBERA_INVALID_ARGUMENT);
    // Without packages: a connection for questions only.
    values = settings();
    values.previewCapability = nullptr;
    LIBERAFX_CHECK(libera_live_preview_create(&values, &callbacks, &engine.preview) == LIBERA_OK);
    const auto text = invitation();
    LIBERAFX_CHECK(libera_live_preview_connect_invitation(engine.preview, text.data(), text.size(), nullptr) == LIBERA_OK);
    LIBERAFX_CHECK(engine.address == "127.0.0.1:8766/preview?protocol=3");
    auto der = std::vector<std::uint8_t>{};
    char out[65];
    LIBERAFX_CHECK(liberafx::livepreview::readPreviewCertificate(certificate, der) &&
        libera_live_preview_check_certificate(engine.preview, engine.socket, der.data(), der.size(), out) == LIBERA_OK &&
        libera_live_preview_socket_opened(engine.preview, engine.socket) == LIBERA_OK);
    engine.tick();
    LIBERAFX_CHECK(engine.sent.size() == 1 && engine.sent[0].find("\"capabilities\":[\"values\",\"assets\"]") != std::string::npos);
    libera_live_preview_destroy(engine.preview);
    values = settings();
    callbacks.setPlayback = nullptr;
    LIBERAFX_CHECK(libera_live_preview_create(&values, &callbacks, &handle) == LIBERA_INVALID_ARGUMENT && !handle);
    LIBERAFX_CHECK(libera_live_preview_tick(nullptr, 0) == LIBERA_INVALID_HANDLE);
    auto preview = Preview{};
    LIBERAFX_CHECK(libera_live_preview_tick(preview.engine.preview, -1) == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_live_preview_send(preview.engine.preview, "{}", 2) == LIBERA_NOT_READY);
    LIBERAFX_CHECK(libera_live_preview_select(preview.engine.preview, "LiberaFX.Preview.1") == LIBERA_INVALID_ARGUMENT);
    LIBERAFX_CHECK(libera_live_preview_discover(preview.engine.preview, "Other") == LIBERA_OK);
    LIBERAFX_CHECK(preview.engine.status().state == LIBERA_LIVE_PREVIEW_SEARCHING);
    preview.engine.tick();
    LIBERAFX_CHECK(preview.engine.status().state == LIBERA_LIVE_PREVIEW_DISCONNECTED);
#if defined(_WIN32)
    LIBERAFX_CHECK(preview.engine.status().problem == LIBERA_LIVE_PREVIEW_BAD_TEST_PIPE);
#else
    LIBERAFX_CHECK(preview.engine.status().problem == LIBERA_LIVE_PREVIEW_NO_DISCOVERY);
#endif
}

} // namespace

int main()
{
    arguments();
    connecting();
    certificates();
    packages();
    controls();
    rules();
    requests();
    feedback();
    lostConnections();
#if defined(_WIN32)
    throughThePipe();
#endif
    return 0;
}
