#include "LiberaFxGodotLibrary.h"

#include "liberafx/LbLibraries.h"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <string>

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

} // namespace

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
    registered_ = liberafx::registerLibraryFile(data_.ptr(), static_cast<std::size_t>(data_.size()), key_);
    return registered_ ? 0 : 2;
}

void LiberaLibraryResource::_bind_methods()
{
    godot::ClassDB::bind_method(godot::D_METHOD("set_data", "bytes"), &LiberaLibraryResource::set_data);
    godot::ClassDB::bind_method(godot::D_METHOD("get_data"), &LiberaLibraryResource::get_data);
    godot::ClassDB::bind_method(godot::D_METHOD("get_library_id"), &LiberaLibraryResource::get_library_id);
    godot::ClassDB::bind_method(godot::D_METHOD("get_library_name"), &LiberaLibraryResource::get_library_name);
    godot::ClassDB::bind_method(godot::D_METHOD("get_library_revision"), &LiberaLibraryResource::get_library_revision);
    godot::ClassDB::bind_method(godot::D_METHOD("is_registered"), &LiberaLibraryResource::is_registered);
}

godot::PackedStringArray LiberaLibraryFormatLoader::_get_recognized_extensions() const
{
    auto extensions = godot::PackedStringArray{};
    extensions.push_back("lfxlib");
    return extensions;
}

bool LiberaLibraryFormatLoader::_handles_type(const godot::StringName& type) const
{
    return type == godot::StringName("LiberaLibraryResource") || type == godot::StringName("Resource");
}

godot::String LiberaLibraryFormatLoader::_get_resource_type(const godot::String& path) const
{
    return path.get_extension().to_lower() == "lfxlib" ? godot::String("LiberaLibraryResource") : godot::String();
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
    godot::ClassDB::register_class<LiberaLibraryResource>();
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
