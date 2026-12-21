// #265 (LiberaFxGodotGpuCpuSprites.cpp): uploads of a batch's member arrays.
#pragma once

#include <godot_cpp/classes/rendering_device.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace liberafx::godot_adapter::gpu_detail::cpu_sprite_gpu_detail {

// #265 render thread: a batch's member arrays into one buffer at consecutive offsets. Each buffer update costs a call
// and a copy command, so small members gather into one update; large ones go straight from their own arrays.
class Uploads final {
public:
    void begin(godot::RenderingDevice& device, const godot::RID& buffer)
    {
        device_ = &device;
        buffer_ = buffer;
        bytes_ = 0;
    }
    void add(std::uint32_t offset, std::uint32_t bytes, const godot::PackedByteArray& source)
    {
        if (bytes == 0) return;
        if (bytes_ != 0 && offset != start_ + bytes_) end();
        if (bytes >= kLbDirect)
        {
            end();
            device_->buffer_update(buffer_, offset, bytes, source);
            return;
        }
        if (bytes_ == 0) start_ = offset;
        if (static_cast<std::uint64_t>(scratch_.size()) < std::uint64_t{bytes_} + bytes)
            scratch_.resize(static_cast<std::int64_t>(std::max<std::uint64_t>(std::uint64_t{bytes_} + bytes, scratch_.size() * 2)));
        std::memcpy(scratch_.ptrw() + bytes_, source.ptr(), bytes);
        bytes_ += bytes;
    }
    void end()
    {
        if (bytes_ != 0) device_->buffer_update(buffer_, start_, bytes_, scratch_);
        bytes_ = 0;
    }

private:
    static constexpr std::uint32_t kLbDirect = 32u * 1024u;
    godot::RenderingDevice* device_ = nullptr;
    godot::RID buffer_;
    godot::PackedByteArray scratch_;
    std::uint32_t start_ = 0, bytes_ = 0;
};

} // namespace liberafx::godot_adapter::gpu_detail::cpu_sprite_gpu_detail
