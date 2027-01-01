#include "LiberaFxGodotPreviewConnection.h"
#include "LiberaFxGodotDevelopment.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_float64_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>

#include <algorithm>
#include <cstring>

namespace liberafx::godot_adapter {

static constexpr uint64_t kLbPreviewMaximumMessage = 16 * 1024 * 1024; // MAX_PACKET_BYTES of the script

static auto textOf(const char* text, uint64_t length) -> godot::String
{
    return godot::String::utf8(text, static_cast<int64_t>(length));
}

static auto bytesOf(const void* data, uint64_t count) -> godot::PackedByteArray
{
    auto out = godot::PackedByteArray{};
    out.resize(static_cast<int64_t>(count));
    if (count) std::memcpy(out.ptrw(), data, static_cast<std::size_t>(count));
    return out;
}

static auto uuidOf(const uint8_t* bytes) -> godot::String
{
    constexpr auto digits = "0123456789abcdef";
    char text[37]{};
    auto at = 0;
    for (auto index = 0; index < 16; ++index)
    {
        if (index == 4 || index == 6 || index == 8 || index == 10) text[at++] = '-';
        text[at++] = digits[bytes[index] >> 4];
        text[at++] = digits[bytes[index] & 15];
    }
    return godot::String{text};
}

/// The callbacks of the library.
struct LiberaPreviewConnection::Engine {
    template<typename... Arguments> static auto call(void* user, const char* method, const Arguments&... arguments) -> godot::Variant
    {
        auto* host = godot::ObjectDB::get_instance(static_cast<LiberaPreviewConnection*>(user)->host_);
        return host ? host->call(method, arguments...) : godot::Variant{};
    }
    /// A script that fails answers null, which is no.
    static auto resultOf(const godot::Variant& accepted) -> LiberaResult
    {
        return accepted.booleanize() ? LIBERA_OK : LIBERA_NOT_READY;
    }

    static LiberaResult LIBERA_INTEROP_CALL open(void* user, uint64_t socket, const char* host, uint32_t port, const char* path,
        const char* certificatePem)
    {
        // Godot's socket does not show the certificate of its connection: it gets this one, already compared with the invitation, as
        // the only one it trusts. The handshake ends with any other, before the request with the token is written.
        char token[65]{};
        if (!certificatePem) return LIBERA_INVALID_ARGUMENT;
        const auto& self = *static_cast<LiberaPreviewConnection*>(user);
        const auto checked = libera_live_preview_check_certificate(self.preview_, socket,
            reinterpret_cast<const uint8_t*>(certificatePem), std::strlen(certificatePem), token);
        if (checked != LIBERA_OK) return checked;
        const auto url = "wss://" + std::string{host} + ':' + std::to_string(port) + path;
        return resultOf(call(user, "_on_socket_open", static_cast<int64_t>(socket), godot::String{url.c_str()},
            godot::String{certificatePem}, godot::String{token}));
    }
    static LiberaResult LIBERA_INTEROP_CALL send(void* user, uint64_t socket, const char* text, uint64_t length)
    {
        return resultOf(call(user, "_on_socket_send", static_cast<int64_t>(socket), textOf(text, length)));
    }
    static void LIBERA_INTEROP_CALL close(void* user, uint64_t socket)
    {
        call(user, "_on_socket_close", static_cast<int64_t>(socket));
    }
    static LiberaResult LIBERA_INTEROP_CALL acceptPackage(void* user, const uint8_t* bytes, uint64_t byteCount, uint32_t, double,
        double timeSeconds, char* error, uint64_t errorCapacity)
    {
        const auto answer = call(user, "_on_package", bytesOf(bytes, byteCount), timeSeconds);
        const auto message = answer.get_type() == godot::Variant::STRING ? static_cast<godot::String>(answer)
                                                                         : godot::String{"The preview script failed."};
        if (message.is_empty()) return LIBERA_OK;
        const auto text = message.utf8();
        const auto length = std::min(static_cast<uint64_t>(std::strlen(text.get_data())), errorCapacity ? errorCapacity - 1 : 0);
        if (errorCapacity) std::memcpy(error, text.get_data(), static_cast<std::size_t>(length)); // the library zeroed it
        return LIBERA_NOT_READY;
    }
    static LiberaResult LIBERA_INTEROP_CALL setPlayback(void* user, uint32_t, double, double timeSeconds)
    {
        call(user, "_on_time", timeSeconds);
        return LIBERA_OK;
    }
    static LiberaResult LIBERA_INTEROP_CALL applyParameters(void* user, const char* json, uint64_t length)
    {
        return resultOf(call(user, "_on_parameters", bytesOf(json, length)));
    }
    static void LIBERA_INTEROP_CALL reset(void* user) { call(user, "_on_reset"); }
    static void LIBERA_INTEROP_CALL ended(void* user) { call(user, "_on_ended"); }
    static LiberaResult LIBERA_INTEROP_CALL setInstances(void* user, const double* matrices, uint32_t count)
    {
        auto values = godot::PackedFloat64Array{};
        values.resize(static_cast<int64_t>(count) * 16);
        std::copy_n(matrices, static_cast<std::size_t>(count) * 16, values.ptrw());
        call(user, "_on_instances", values);
        return LIBERA_OK; // a player that cannot is a problem of the effect, not of the connection
    }
    static void LIBERA_INTEROP_CALL setQuality(void* user, int32_t tier) { call(user, "_on_quality", tier); }
    static void LIBERA_INTEROP_CALL setLodDistance(void* user, double metres) { call(user, "_on_lod_distance", metres); }
    static void LIBERA_INTEROP_CALL sendSignals(void* user, const uint8_t* nodeIds, uint32_t count, double timeSeconds)
    {
        auto nodes = godot::PackedStringArray{};
        for (auto index = 0u; index < count; ++index) nodes.append(uuidOf(nodeIds + index * 16));
        call(user, "_on_signals", nodes, timeSeconds);
    }
    static void LIBERA_INTEROP_CALL compileError(void* user, const char* text, uint64_t length)
    {
        call(user, "_on_compile_error", textOf(text, length));
    }
    static void LIBERA_INTEROP_CALL answerRequest(void* user, const char* json, uint64_t length)
    {
        call(user, "_on_request", textOf(json, length));
    }
    /// The script gives what its players report (statistics of liberafx_package_preview.gd).
    static void LIBERA_INTEROP_CALL readStatistics(void* user, LiberaLivePreviewStatistics* out)
    {
        auto& kept = static_cast<LiberaPreviewConnection*>(user)->statistics_;
        kept = {};
        const auto keep = [&kept](const godot::Variant& text) {
            return kept.texts.emplace_back(static_cast<godot::String>(text).utf8().get_data()).c_str();
        };
        const auto answer = call(user, "_on_statistics");
        if (answer.get_type() != godot::Variant::DICTIONARY) return;
        const auto read = static_cast<godot::Dictionary>(answer);
        const auto counters = static_cast<godot::Array>(read["counters"]);
        for (auto index = int64_t{}; index < counters.size(); ++index)
        {
            const auto player = static_cast<godot::Dictionary>(counters[index]);
            const auto ids = player.keys();
            for (auto id = int64_t{}; id < ids.size(); ++id)
            {
                const auto counter = static_cast<godot::Dictionary>(player[ids[id]]);
                kept.counters.push_back({keep(ids[id]), static_cast<uint64_t>(static_cast<int64_t>(counter["value"]))});
            }
        }
        const auto groups = static_cast<godot::Array>(read["groups"]);
        for (auto index = int64_t{}; index < groups.size(); ++index)
        {
            const auto item = static_cast<godot::Dictionary>(groups[index]);
            auto group = LiberaLivePreviewGroup{};
            group.id = keep(item["id"]);
            group.name = keep(item["name"]);
            group.rejected = static_cast<uint64_t>(static_cast<int64_t>(item["rejected"]));
            group.limit = static_cast<uint64_t>(static_cast<int64_t>(item["limit"]));
            group.memory = static_cast<bool>(item["memory"]) ? 1 : 0;
            kept.groups.push_back(group);
        }
        const auto boxes = static_cast<godot::Array>(read["boxes"]);
        for (auto index = int64_t{}; index < boxes.size(); ++index)
        {
            const auto item = static_cast<godot::Dictionary>(boxes[index]);
            auto box = LiberaLivePreviewBox{};
            box.node = keep(item["node"]);
            box.renderer = keep(item["renderer"]);
            box.camera = static_cast<bool>(item["camera"]) ? 1 : 0;
            const auto corner = [&item](const char* name, double (&place)[3]) {
                const auto values = static_cast<godot::PackedFloat64Array>(item[name]);
                if (values.size() == 3) std::copy_n(values.ptr(), 3, place);
            };
            corner("min", box.minimum);
            corner("max", box.maximum);
            corner("near_min", box.nearMinimum);
            corner("near_max", box.nearMaximum);
            kept.boxes.push_back(box);
        }
        const auto reports = static_cast<godot::PackedStringArray>(read["reports"]);
        for (auto index = int64_t{}; index < reports.size(); ++index) kept.reports.push_back(keep(reports[index]));

        out->playing = static_cast<bool>(read["playing"]) ? 1 : 0;
        out->signalValuesPerFrame = static_cast<uint32_t>(static_cast<int64_t>(read["signal_values_per_frame"]));
        out->counterCount = static_cast<uint32_t>(kept.counters.size());
        out->groupCount = static_cast<uint32_t>(kept.groups.size());
        out->boxCount = static_cast<uint32_t>(kept.boxes.size());
        out->reportCount = static_cast<uint32_t>(kept.reports.size());
        out->counters = kept.counters.data();
        out->groups = kept.groups.data();
        out->boxes = kept.boxes.data();
        out->reports = kept.reports.data();
    }
};

LiberaPreviewConnection::~LiberaPreviewConnection() { libera_live_preview_destroy(preview_); }

bool LiberaPreviewConnection::setup(godot::Object* host, const godot::PackedStringArray& capabilities, const godot::String& renderer)
{
    if (preview_ || !host) return false;
    host_ = host->get_instance_id();
    auto texts = std::vector<std::string>{};
    for (auto index = int64_t{}; index < capabilities.size(); ++index) texts.emplace_back(capabilities[index].utf8().get_data());
    auto names = std::vector<const char*>{};
    for (const auto& text : texts) names.push_back(text.c_str());
    const auto rendererId = renderer.utf8();
    auto settings = LiberaLivePreviewSettings{};
    settings.structSize = sizeof(settings);
    settings.flags = LIBERA_LIVE_PREVIEW_NEEDS_CERTIFICATE | LIBERA_LIVE_PREVIEW_THIS_COMPUTER_ONLY;
    settings.engine = "Godot";
    settings.previewCapability = "godotPackagePreview";
    settings.capabilities = names.data();
    settings.capabilityCount = static_cast<uint32_t>(names.size());
    settings.maximumMessage = kLbPreviewMaximumMessage;
    settings.renderer = rendererId.get_data();
    auto engine = LiberaLivePreviewEngine{};
    engine.structSize = sizeof(engine);
    engine.user = this;
    engine.open = &Engine::open;
    engine.send = &Engine::send;
    engine.close = &Engine::close;
    engine.acceptPackage = &Engine::acceptPackage;
    engine.setPlayback = &Engine::setPlayback;
    engine.applyParameters = &Engine::applyParameters;
    engine.reset = &Engine::reset;
    engine.ended = &Engine::ended;
    engine.setInstances = &Engine::setInstances;
    engine.setQuality = &Engine::setQuality;
    engine.setLodDistance = &Engine::setLodDistance;
    engine.sendSignals = &Engine::sendSignals;
    engine.compileError = &Engine::compileError;
    engine.readStatistics = &Engine::readStatistics;
    engine.answerRequest = &Engine::answerRequest;
    return libera_live_preview_create(&settings, &engine, &preview_) == LIBERA_OK;
}

int LiberaPreviewConnection::find_editor(const godot::String& test_pipe)
{
    const auto pipe = test_pipe.utf8();
    return libera_live_preview_discover(preview_, test_pipe.is_empty() ? nullptr : pipe.get_data());
}

godot::Array LiberaPreviewConnection::get_found_editors() const
{
    auto out = godot::Array{};
    const auto count = status().candidateCount;
    for (auto index = 0u; index < count; ++index)
    {
        auto candidate = LiberaLivePreviewCandidate{};
        candidate.structSize = sizeof(candidate);
        if (libera_live_preview_candidate(preview_, index, &candidate) != LIBERA_OK) continue;
        auto item = godot::Dictionary{};
        item["pipe"] = godot::String::utf8(candidate.pipeName);
        item["process_id"] = static_cast<int64_t>(candidate.processId);
        out.append(item);
    }
    return out;
}

int LiberaPreviewConnection::select_editor(const godot::String& pipe)
{
    return libera_live_preview_select(preview_, pipe.utf8().get_data());
}

int LiberaPreviewConnection::connect_invitation(const godot::String& invitation, const godot::String& certificate)
{
    const auto text = invitation.utf8();
    return libera_live_preview_connect_invitation(preview_, text.get_data(), std::strlen(text.get_data()), certificate.utf8().get_data());
}

void LiberaPreviewConnection::disconnect_editor() { libera_live_preview_disconnect(preview_); }
int LiberaPreviewConnection::tick(double seconds) { return libera_live_preview_tick(preview_, seconds); }
void LiberaPreviewConnection::effect_stopped() { libera_live_preview_effect_stopped(preview_); }

int LiberaPreviewConnection::send(const godot::String& text)
{
    const auto utf8 = text.utf8();
    return libera_live_preview_send(preview_, utf8.get_data(), std::strlen(utf8.get_data()));
}

int LiberaPreviewConnection::socket_opened(int64_t socket)
{
    return libera_live_preview_socket_opened(preview_, static_cast<uint64_t>(socket));
}

int LiberaPreviewConnection::socket_received(int64_t socket, const godot::PackedByteArray& message, bool is_text)
{
    return libera_live_preview_socket_received(preview_, static_cast<uint64_t>(socket), message.ptr(),
        static_cast<uint64_t>(message.size()), is_text ? 1 : 0);
}

int LiberaPreviewConnection::socket_closed(int64_t socket)
{
    return libera_live_preview_socket_closed(preview_, static_cast<uint64_t>(socket));
}

LiberaLivePreviewStatus LiberaPreviewConnection::status() const
{
    auto out = LiberaLivePreviewStatus{};
    out.structSize = sizeof(out);
    libera_live_preview_status(preview_, &out);
    return out;
}

void LiberaPreviewConnection::_bind_methods()
{
    using Self = LiberaPreviewConnection;
    using godot::ClassDB;
    using godot::D_METHOD;
    ClassDB::bind_method(D_METHOD("setup", "host", "capabilities", "renderer"), &Self::setup);
    ClassDB::bind_method(D_METHOD("find_editor", "test_pipe"), &Self::find_editor);
    ClassDB::bind_method(D_METHOD("get_found_editors"), &Self::get_found_editors);
    ClassDB::bind_method(D_METHOD("select_editor", "pipe"), &Self::select_editor);
    ClassDB::bind_method(D_METHOD("connect_invitation", "invitation", "certificate"), &Self::connect_invitation);
    ClassDB::bind_method(D_METHOD("disconnect_editor"), &Self::disconnect_editor);
    ClassDB::bind_method(D_METHOD("tick", "seconds"), &Self::tick);
    ClassDB::bind_method(D_METHOD("send", "text"), &Self::send);
    ClassDB::bind_method(D_METHOD("effect_stopped"), &Self::effect_stopped);
    ClassDB::bind_method(D_METHOD("get_state"), &Self::get_state);
    ClassDB::bind_method(D_METHOD("get_problem"), &Self::get_problem);
    ClassDB::bind_method(D_METHOD("get_attempt"), &Self::get_attempt);
    ClassDB::bind_method(D_METHOD("get_attempt_count"), &Self::get_attempt_count);
    ClassDB::bind_method(D_METHOD("get_program_sequence"), &Self::get_program_sequence);
    ClassDB::bind_method(D_METHOD("socket_opened", "socket"), &Self::socket_opened);
    ClassDB::bind_method(D_METHOD("socket_received", "socket", "message", "is_text"), &Self::socket_received);
    ClassDB::bind_method(D_METHOD("socket_closed", "socket"), &Self::socket_closed);
}

double LiberaPreviewClock::next(double effect_time, int64_t steps, double milliseconds)
{
    auto delta = 0.0;
    const auto order = clock_.next(effect_time, static_cast<uint32_t>(std::clamp<int64_t>(steps, 0, UINT32_MAX)), milliseconds, delta);
    return order == host::PreviewClock::Order::Restart ? -1.0 : delta;
}

void LiberaPreviewClock::_bind_methods()
{
    using godot::ClassDB;
    using godot::D_METHOD;
    ClassDB::bind_method(D_METHOD("set_time", "seconds"), &LiberaPreviewClock::set_time);
    ClassDB::bind_method(D_METHOD("next", "effect_time", "steps", "milliseconds"), &LiberaPreviewClock::next);
    ClassDB::bind_method(D_METHOD("is_behind", "effect_time"), &LiberaPreviewClock::is_behind);
}

void registerPreviewConnection()
{
    godot::ClassDB::register_class<LiberaPreviewConnection>();
    godot::ClassDB::register_class<LiberaPreviewClock>();
}

} // namespace liberafx::godot_adapter
