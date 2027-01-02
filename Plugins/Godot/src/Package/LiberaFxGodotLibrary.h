#pragma once

#include <godot_cpp/classes/resource.hpp>
#include <godot_cpp/classes/resource_format_loader.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <array>
#include <cstdint>
#include <memory>

namespace liberafx { struct SpawnablePackageLibrarySlot; }
namespace liberafx::host { class EffectPlan; }

namespace liberafx::godot_adapter {

// #244: "'Rocks' (8c1e…) output 'Surface'": how messages name a soft library slot.
godot::String librarySlotLabel(const SpawnablePackageLibrarySlot& slot);

// #589: what a package plays with its soft libraries, held by its resource (liberafx_package.gd, `bound`) beside what was read of the package itself,
// so that the next play reads and hashes nothing.
class LiberaBoundPackage final : public godot::RefCounted {
    GDCLASS(LiberaBoundPackage, godot::RefCounted)

public:
    std::shared_ptr<const host::EffectPlan> own, plan;
    godot::PackedByteArray bytes; // to play; empty: problem says why not
    godot::String problem;
    bool waits = false; // a slot has no library yet

    godot::PackedByteArray get_bytes() const { return bytes; }
    godot::String get_problem() const { return problem; }
    bool get_waits() const { return waits; }

protected:
    static void _bind_methods();
};

// #215/#244 (docs/design/shared-libraries.md §5.3): a soft Point Set library (.lfxpts: one Point Set Output of a library).
// An imported effect (LiberaFxPackage) holds one per soft library slot in soft_libraries, so Godot loads them with the
// effect (they are its dependencies); importing the effect's .lfxbundle fills them. While the resource lives its content
// is registered with LIBERA FX. bind_to gives the package bytes that read this library in a slot: any library with the
// slot's output name and point kind fits, so another shape can be swapped in.
class LiberaLibraryResource final : public godot::Resource {
    GDCLASS(LiberaLibraryResource, godot::Resource)

public:
    ~LiberaLibraryResource() override;
    // Validates and registers a .lfxpts file in place of the previous content; 0 or a LIBERA result code.
    int set_data(const godot::PackedByteArray& bytes);
    godot::PackedByteArray get_data() const { return data_; }
    godot::String get_library_id() const { return id_; }
    godot::String get_library_name() const { return name_; }
    int64_t get_library_revision() const { return revision_; }
    godot::String get_library_output() const { return output_; }
    int get_point_kind() const { return pointKind_; }
    bool is_registered() const { return registered_; }
    // #244: the package bytes with soft slot `slot` reading this library; empty when it does not fit (fit_error says why).
    godot::PackedByteArray bind_to(const godot::PackedByteArray& packageBytes, int slot) const;
    // Empty when this library fits the package's slot, else the reason (naming the slot's library, id and output).
    godot::String fit_error(const godot::PackedByteArray& packageBytes, int slot) const;
    // The package's soft library slots: {name, id, output, point_kind, label, registered} each.
    static godot::Array package_slots(const godot::PackedByteArray& packageBytes);
    // libraries[i] (LiberaLibraryResource, or null) in slot i of the package. before: the answer of the last call, or null.
    static godot::Ref<LiberaBoundPackage> bind_package(const godot::PackedByteArray& packageBytes, bool importChecked, const godot::Array& libraries,
        const godot::Ref<LiberaBoundPackage>& before);
    // The files of a .lfxbundle: {kind (1 effect, 2 library), slot, name, bytes} each; empty when it is not a bundle.
    static godot::Array read_bundle(const godot::PackedByteArray& bundleBytes);

protected:
    static void _bind_methods();

private:
    void unregister();
    godot::PackedByteArray data_;
    godot::String id_;
    godot::String name_;
    godot::String output_;
    int pointKind_ = 0;
    int64_t revision_ = 0;
    std::array<std::uint8_t, 16> key_{};
    bool registered_ = false;
};

// Loads .lfxpts files as LiberaLibraryResource.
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
