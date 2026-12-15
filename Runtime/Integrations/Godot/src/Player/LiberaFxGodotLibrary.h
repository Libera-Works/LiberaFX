#pragma once

#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/resource_format_loader.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <array>
#include <cstdint>

namespace liberafx::godot_adapter {

// #215 (docs/design/shared-libraries.md §5.3): a soft Point Set library (.lfxlib, exported beside an effect). Load it the
// Godot way (load, ResourceLoader.load_threaded_request); while the resource lives its content is registered with LIBERA
// FX, and effects that read it softly can start (play_package returns NOT_READY (7) until then).
class LiberaLibraryResource final : public godot::Resource {
    GDCLASS(LiberaLibraryResource, godot::Resource)

public:
    ~LiberaLibraryResource() override;
    // Validates and registers a .lfxlib file in place of the previous content; 0 or a LIBERA result code.
    int set_data(const godot::PackedByteArray& bytes);
    godot::PackedByteArray get_data() const { return data_; }
    godot::String get_library_id() const { return id_; }
    godot::String get_library_name() const { return name_; }
    int64_t get_library_revision() const { return revision_; }
    bool is_registered() const { return registered_; }

protected:
    static void _bind_methods();

private:
    void unregister();
    godot::PackedByteArray data_;
    godot::String id_;
    godot::String name_;
    int64_t revision_ = 0;
    std::array<std::uint8_t, 16> key_{};
    bool registered_ = false;
};

// Loads .lfxlib files as LiberaLibraryResource.
class LiberaLibraryFormatLoader final : public godot::ResourceFormatLoader {
    GDCLASS(LiberaLibraryFormatLoader, godot::ResourceFormatLoader)

public:
    godot::PackedStringArray _get_recognized_extensions() const override;
    bool _handles_type(const godot::StringName& type) const override;
    godot::String _get_resource_type(const godot::String& path) const override;
    godot::Variant _load(const godot::String& path, const godot::String& originalPath, bool useSubThreads, int32_t cacheMode) const override;

protected:
    static void _bind_methods() {}
};

void registerLibraryClasses();
void unregisterLibraryLoader();

} // namespace liberafx::godot_adapter
