#pragma once

#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/thread.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <godot_cpp/variant/rid.hpp>

namespace liberafx::godot_adapter {

// The floats that the CPU writes for the instances of a MultiMesh, in bytes, as the render device takes them without a copy.
struct InstanceRows final {
    godot::PackedByteArray bytes;

    auto size() const -> std::int64_t { return bytes.size() / static_cast<std::int64_t>(sizeof(float)); }
    void resize(std::int64_t count) { bytes.resize(count * static_cast<std::int64_t>(sizeof(float))); }
    auto ptr() const -> const float* { return reinterpret_cast<const float*>(bytes.ptr()); }
    auto ptrw() -> float* { return reinterpret_cast<float*>(bytes.ptrw()); }
};

class OwnedRenderingRid final {
public:
    OwnedRenderingRid() = default;
    explicit OwnedRenderingRid(godot::RID rid) : rid_(rid) {}
    OwnedRenderingRid(const OwnedRenderingRid&) = delete;
    auto operator=(const OwnedRenderingRid&) -> OwnedRenderingRid& = delete;

    OwnedRenderingRid(OwnedRenderingRid&& other) noexcept : rid_(other.release()) {}

    auto operator=(OwnedRenderingRid&& other) noexcept -> OwnedRenderingRid&
    {
        if (this != &other) {
            reset();
            rid_ = other.release();
        }
        return *this;
    }

    ~OwnedRenderingRid()
    {
        reset();
    }

    auto get() const -> const godot::RID&
    {
        return rid_;
    }

    auto isValid() const -> bool
    {
        return rid_.is_valid();
    }

    void reset() noexcept
    {
        if (!rid_.is_valid()) {
            return;
        }
        if (!godot::Thread::is_main_thread()) {
            godot::UtilityFunctions::push_error(
                "RenderingServer RIDs must be released on the Godot main thread.");
            rid_ = godot::RID{};
            return;
        }
        auto* server = godot::RenderingServer::get_singleton();
        if (server) {
            server->free_rid(rid_);
        }
        rid_ = godot::RID{};
    }

private:
    auto release() noexcept -> godot::RID
    {
        auto rid = rid_;
        rid_ = godot::RID{};
        return rid;
    }

    godot::RID rid_;
};

}
