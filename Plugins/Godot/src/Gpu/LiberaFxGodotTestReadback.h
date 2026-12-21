// Verification only (#312): blocking buffer readbacks that also hold on Direct3D 12.
#pragma once
#include <godot_cpp/classes/rendering_device.hpp>

namespace liberafx::godot_adapter {

// Render thread. Sends everything recorded so far to the GPU and waits for it. Call it before RenderingDevice::
// buffer_get_data reads a buffer that this frame's commands may already have read.
//
// Why: Godot 4.8 places a barrier between two different reads of one buffer (a compute shader, then a copy) but takes the
// "before" stages only from commands that wrote the buffer. Without a fitting one its Direct3D 12 driver falls back to
// "before: anything" with an exact "after", which Direct3D 12 refuses: the command list does not close (0x80070057) and
// the device is lost. A finished frame's stages are all known, so the copy is then valid.
inline void finishRecordedWork(godot::RenderingDevice& device)
{
    auto marker = device.storage_buffer_create(16);
    if (!marker.is_valid()) return;
    device.buffer_get_data(marker); // submits the frame and waits for every frame
    device.free_rid(marker);
}

} // namespace liberafx::godot_adapter
