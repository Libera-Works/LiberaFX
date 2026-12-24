// The Post Process composite drawn as a full-screen triangle (#387, docs/design/post-process.md): the Mobile renderer's scene
// colour is not writable by a compute shader. The same arithmetic as the compute pass (PostProcessColour.lsl). Render thread.
#pragma once
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/rid.hpp>
#include <cstdint>
#include <map>

namespace godot { class RenderingDevice; }

namespace liberafx::godot_adapter {

class PostProcessDraw final {
public:
    enum Pass { Composite = 0, Copy = 1 };
    // Compiles what is missing; false (and one error in the log) when that fails.
    auto ensure(godot::RenderingDevice& rd) -> bool;
    // Draws `from` over the whole of `to`. `constants` is the composite's push constant block.
    void draw(godot::RenderingDevice& rd, Pass pass, const godot::RID& from, const godot::RID& to, const godot::RID& distortion,
        const godot::RID& sampler, const godot::PackedByteArray& constants);
    void release(godot::RenderingDevice& rd);

private:
    godot::RID shaders_[2];
    std::map<std::int64_t, godot::RID> pipelines_[2]; // by framebuffer format
    bool failed_ = false;
};

}
