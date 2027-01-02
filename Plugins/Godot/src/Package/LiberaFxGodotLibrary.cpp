#include "LiberaFxGodotLibrary.h"
#include "../Procedural/LiberaFxGodotTextureAssets.h"

#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Package/LbLibraries.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <algorithm>
#include <string>
#include <vector>

namespace liberafx::godot_adapter {

namespace {

constexpr int64_t kLbMaxLibraryFileBytes = 64ll * 1024 * 1024 + 2048;
godot::Ref<LiberaLibraryFormatLoader> libraryLoader;

auto guidText(const std::array<std::uint8_t, 16>& id) -> godot::String
{
    static const char* const digits = "0123456789abcdef";
    auto text = std::string{};
    for (auto i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) text += '-';
        text += digits[id[i] >> 4];
        text += digits[id[i] & 15];
    }
    return godot::String(text.c_str());
}

auto loadSlots(const godot::PackedByteArray& bytes, SpawnablePackage& package) -> bool
{
    return !bytes.is_empty() && loadSpawnablePackage(bytes.ptr(), static_cast<std::size_t>(bytes.size()), package) == Result::Ok;
}

} // namespace

godot::String librarySlotLabel(const SpawnablePackageLibrarySlot& slot)
{
    return godot::String("'") + godot::String::utf8(slot.name.c_str()) + "' (" + guidText(slot.id) + ") output '" +
           godot::String::utf8(slot.output.c_str()) + "'";
}

LiberaLibraryResource::~LiberaLibraryResource()
{
    unregister();
}

void LiberaLibraryResource::unregister()
{
    if (!registered_) return;
    liberafx::unregisterLibrary(key_);
    registered_ = false;
}

int LiberaLibraryResource::set_data(const godot::PackedByteArray& bytes)
{
    auto info = liberafx::LibraryFileInfo{};
    if (bytes.is_empty() || bytes.size() > kLbMaxLibraryFileBytes || !liberafx::readLibraryFile(bytes.ptr(), static_cast<std::size_t>(bytes.size()), info))
        return 2; // LIBERA_INVALID_BINARY
    unregister();
    data_ = bytes;
    id_ = guidText(info.id);
    name_ = godot::String::utf8(info.name.c_str());
    revision_ = static_cast<int64_t>(info.revision);
    output_ = godot::String::utf8(info.output.c_str());
    pointKind_ = info.pointKind;
    registered_ = liberafx::registerLibraryFile(data_.ptr(), static_cast<std::size_t>(data_.size()), key_);
    return registered_ ? 0 : 2;
}

godot::String LiberaLibraryResource::fit_error(const godot::PackedByteArray& packageBytes, int slot) const
{
    auto package = SpawnablePackage{};
    if (!loadSlots(packageBytes, package)) return "Not a LIBERA FX package.";
    if (slot < 0 || static_cast<std::size_t>(slot) >= package.softLibraries.size())
        return godot::String("The effect has no soft library slot ") + godot::String::num_int64(slot) + ".";
    const auto& target = package.softLibraries[static_cast<std::size_t>(slot)];
    using S = godot::String;
    const S self = get_path().is_empty() ? S("'") + name_ + S("'") : get_path();
    const S kind = pointKind_ == kLbLibraryPointKindCurve ? S("a curve") : S("points");
    const S wanted = target.pointKind == kLbLibraryPointKindCurve ? S("a curve") : S("points");
    auto column = LibraryColumn{};
    switch (libraryFits(target, data_.ptr(), static_cast<std::size_t>(data_.size()), &column)) {
    case LibraryFit::Ok:
        return {};
    case LibraryFit::Output:
        return self + S(" holds the Point Set output '") + output_ + S("'; the slot for ") + librarySlotLabel(target) +
               S(" needs output '") + S::utf8(target.output.c_str()) + S("'.");
    case LibraryFit::PointKind:
        return self + S(" holds ") + kind + S("; the slot for ") + librarySlotLabel(target) + S(" reads ") + wanted + S(".");
    case LibraryFit::Attribute: {
        static const char* const types[] = {"Float", "Float2", "Float3", "Float4"};
        return self + S(" has no attribute '") + S::utf8(column.name.c_str()) + S("' of type ") +
               S(types[std::clamp<int>(column.width, 1, 4) - 1]) + S("; the effect reads it from the slot for ") +
               librarySlotLabel(target) + S(".");
    }
    default:
        return self + S(" is not a valid .lfxpts library.");
    }
}

godot::PackedByteArray LiberaLibraryResource::bind_to(const godot::PackedByteArray& packageBytes, int slot) const
{
    auto bound = std::vector<std::uint8_t>{};
    auto fit = LibraryFit::Ok;
    if (packageBytes.is_empty() || slot < 0 ||
        bindLibrary(packageBytes.ptr(), static_cast<std::size_t>(packageBytes.size()), static_cast<std::uint32_t>(slot), data_.ptr(),
            static_cast<std::size_t>(data_.size()), bound, fit) != Result::Ok)
        return {};
    auto out = godot::PackedByteArray{};
    out.resize(static_cast<int64_t>(bound.size()));
    std::copy(bound.begin(), bound.end(), out.ptrw());
    return out;
}

godot::Array LiberaLibraryResource::package_slots(const godot::PackedByteArray& packageBytes)
{
    auto slots = godot::Array{};
    auto package = SpawnablePackage{};
    if (!loadSlots(packageBytes, package)) return slots;
    for (const auto& slot : package.softLibraries) {
        auto entry = godot::Dictionary{};
        entry["name"] = godot::String::utf8(slot.name.c_str());
        entry["id"] = guidText(slot.id);
        entry["output"] = godot::String::utf8(slot.output.c_str());
        entry["point_kind"] = static_cast<int64_t>(slot.pointKind);
        entry["label"] = librarySlotLabel(slot);
        entry["registered"] = libraryRegistered(slot);
        slots.push_back(entry);
    }
    return slots;
}

godot::Ref<LiberaBoundPackage> LiberaLibraryResource::bind_package(const godot::PackedByteArray& packageBytes, bool importChecked,
    const godot::Array& libraries, const godot::Ref<LiberaBoundPackage>& before)
{
    auto made = godot::Ref<LiberaBoundPackage>{};
    made.instantiate();
    auto& plans = host::processEffectPlans();
    const auto size = static_cast<std::size_t>(packageBytes.size());
    const auto read = packageBytes.is_empty() ? Result::InvalidArgument
        : importChecked ? plans.getImported(packageBytes.ptr(), size, made->own) : plans.get(packageBytes.ptr(), size, made->own);
    if (read != Result::Ok || made->own->package().softLibraries.empty()) { // the play says what is wrong with it
        made->bytes = packageBytes;
        return made;
    }
    const auto& slots = made->own->package().softLibraries;
    auto files = std::vector<BoundLibrary>{};
    auto bound = std::vector<const LiberaLibraryResource*>{};
    for (auto index = std::size_t{}; index < slots.size(); ++index) {
        const auto place = static_cast<int64_t>(index);
        const auto* library = place < libraries.size() ? godot::Object::cast_to<LiberaLibraryResource>(static_cast<godot::Object*>(libraries[place])) : nullptr;
        if (!library) {
            made->waits = true;
            made->problem = godot::String("The effect reads the soft Point Set library ") + librarySlotLabel(slots[index]) +
                ", which is not bound (soft_libraries[" + godot::String::num_int64(place) + "]).";
            return made;
        }
        bound.push_back(library);
        files.push_back({library->data_.ptr(), static_cast<std::size_t>(library->data_.size()), library->key_});
    }
    auto slot = std::size_t{};
    if (const auto result = plans.bind(made->own, files.data(), files.size(), made->plan, &slot); result != Result::Ok) {
        made->problem = bound[slot]->fit_error(packageBytes, static_cast<int>(slot));
        if (made->problem.is_empty())
            made->problem = godot::String("soft_libraries[") + godot::String::num_int64(static_cast<int64_t>(slot)) +
                (result == Result::NotReady ? "] did not register." : "] cannot be bound.");
        return made;
    }
    if (before.is_valid() && before->plan == made->plan) return before;
    const auto bytes = plans.bytes(*made->plan);
    made->bytes.resize(static_cast<int64_t>(bytes.size()));
    std::copy(bytes.begin(), bytes.end(), made->bytes.ptrw());
    return made;
}

void LiberaBoundPackage::_bind_methods()
{
    godot::ClassDB::bind_method(godot::D_METHOD("get_bytes"), &LiberaBoundPackage::get_bytes);
    godot::ClassDB::bind_method(godot::D_METHOD("get_problem"), &LiberaBoundPackage::get_problem);
    godot::ClassDB::bind_method(godot::D_METHOD("get_waits"), &LiberaBoundPackage::get_waits);
}

godot::Array LiberaLibraryResource::read_bundle(const godot::PackedByteArray& bundleBytes)
{
    auto out = godot::Array{};
    auto files = std::vector<BundleFile>{};
    if (bundleBytes.is_empty() || !readBundle(bundleBytes.ptr(), static_cast<std::size_t>(bundleBytes.size()), files)) return out;
    for (const auto& file : files) {
        auto entry = godot::Dictionary{};
        entry["kind"] = static_cast<int64_t>(file.kind);
        entry["slot"] = file.kind == 1 ? int64_t{-1} : static_cast<int64_t>(file.slot);
        entry["name"] = godot::String::utf8(file.name.c_str());
        entry["bytes"] = bundleBytes.slice(static_cast<int64_t>(file.offset), static_cast<int64_t>(file.offset + file.size));
        out.push_back(entry);
    }
    return out;
}

void LiberaLibraryResource::_bind_methods()
{
    godot::ClassDB::bind_method(godot::D_METHOD("set_data", "bytes"), &LiberaLibraryResource::set_data);
    godot::ClassDB::bind_method(godot::D_METHOD("get_data"), &LiberaLibraryResource::get_data);
    // #244: a property, so a reload in place (ResourceLoader CACHE_MODE_REPLACE, e.g. a .lfxbundle with a newer revision)
    // gives the cached resource the new file's content and registration.
    ADD_PROPERTY(godot::PropertyInfo(godot::Variant::PACKED_BYTE_ARRAY, "data", godot::PROPERTY_HINT_NONE, "", godot::PROPERTY_USAGE_STORAGE),
        "set_data", "get_data");
    godot::ClassDB::bind_method(godot::D_METHOD("get_library_id"), &LiberaLibraryResource::get_library_id);
    godot::ClassDB::bind_method(godot::D_METHOD("get_library_name"), &LiberaLibraryResource::get_library_name);
    godot::ClassDB::bind_method(godot::D_METHOD("get_library_revision"), &LiberaLibraryResource::get_library_revision);
    godot::ClassDB::bind_method(godot::D_METHOD("is_registered"), &LiberaLibraryResource::is_registered);
    godot::ClassDB::bind_method(godot::D_METHOD("get_library_output"), &LiberaLibraryResource::get_library_output);
    godot::ClassDB::bind_method(godot::D_METHOD("get_point_kind"), &LiberaLibraryResource::get_point_kind);
    godot::ClassDB::bind_method(godot::D_METHOD("bind_to", "package_bytes", "slot"), &LiberaLibraryResource::bind_to);
    godot::ClassDB::bind_method(godot::D_METHOD("fit_error", "package_bytes", "slot"), &LiberaLibraryResource::fit_error);
    godot::ClassDB::bind_static_method("LiberaLibraryResource", godot::D_METHOD("package_slots", "package_bytes"),
        &LiberaLibraryResource::package_slots);
    godot::ClassDB::bind_static_method("LiberaLibraryResource", godot::D_METHOD("bind_package", "package_bytes", "import_checked", "libraries", "before"),
        &LiberaLibraryResource::bind_package);
    godot::ClassDB::bind_static_method("LiberaLibraryResource", godot::D_METHOD("read_bundle", "bundle_bytes"),
        &LiberaLibraryResource::read_bundle);
}

godot::PackedStringArray LiberaLibraryFormatLoader::_get_recognized_extensions() const
{
    auto extensions = godot::PackedStringArray{};
    extensions.push_back("lfxpts");
    return extensions;
}

bool LiberaLibraryFormatLoader::_handles_type(const godot::StringName& type) const
{
    return type == godot::StringName("LiberaLibraryResource") || type == godot::StringName("Resource");
}

godot::String LiberaLibraryFormatLoader::_get_resource_type(const godot::String& path) const
{
    return path.get_extension().to_lower() == "lfxpts" ? godot::String("LiberaLibraryResource") : godot::String();
}

godot::Variant LiberaLibraryFormatLoader::_load(const godot::String& path, const godot::String&, bool, int32_t) const
{
    const auto bytes = godot::FileAccess::get_file_as_bytes(path);
    godot::Ref<LiberaLibraryResource> resource;
    resource.instantiate();
    if (resource->set_data(bytes) != 0) return godot::Variant(static_cast<int64_t>(godot::ERR_FILE_CORRUPT));
    return resource;
}

void registerLibraryClasses()
{
    godot::ClassDB::register_internal_class<LiberaBoundPackage>();
    godot::ClassDB::register_class<LiberaLibraryResource>();
    registerTextureAssets(); // #357
    godot::ClassDB::register_internal_class<LiberaLibraryFormatLoader>();
    libraryLoader.instantiate();
    godot::ResourceLoader::get_singleton()->add_resource_format_loader(libraryLoader);
}

void unregisterLibraryLoader()
{
    if (libraryLoader.is_null()) return;
    godot::ResourceLoader::get_singleton()->remove_resource_format_loader(libraryLoader);
    libraryLoader.unref();
}

} // namespace liberafx::godot_adapter
