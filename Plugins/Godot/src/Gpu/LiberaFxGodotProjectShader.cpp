// #326: the project's own GPU particle interpreter (LiberaFxGodotProjectShader.h).
#include "LiberaFxGodotProjectShader.h"
#include "Shaders/LiberaGpuParticle.h"
#include "liberafx/engine/Package/LbJson.h"

#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/variant/packed_string_array.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <mutex>
#include <set>
#include <string_view>

namespace liberafx::godot_adapter::project_shader {

namespace {

using namespace godot;

struct State final {
    std::mutex lock;
    String path;
    std::shared_ptr<const Interpreter> interpreter;
    std::set<std::string> noted; // packs
};

auto state() -> State&
{
    static auto* instance = new State{}; // leaked: a String must not be released after Godot is gone
    return *instance;
}

void report(const String& text)
{
    UtilityFunctions::push_error("Libera FX: ", text, " Effects without the project's shader functions still play.");
}

auto read(const String& path) -> std::shared_ptr<const Interpreter>
{
    const auto bytes = FileAccess::get_file_as_bytes(path);
    if (bytes.is_empty())
    {
        report(String("the project interpreter ") + path + " (" + kLbInterpreterSetting + ") is missing or empty.");
        return nullptr;
    }
    const auto* text = reinterpret_cast<const char*>(bytes.ptr());
    const auto length = static_cast<std::size_t>(bytes.size());
    auto root = json::Value{};
    auto result = std::make_shared<Interpreter>();
    if (json::parse(std::string_view(text, length), root))
    {
        result->simulate = root["simulate"].string();
        for (const auto& file : root["files"].items()) result->files.emplace_back(file.string());
    }
    // Made from the same interpreter as this plugin's: other bindings or packet fields would draw nonsense without an error.
    // String(const char*) reads Latin-1: the text has other characters in its comments, and the hash would never match.
    const auto shipped = String::utf8(liberafx::gpu::shaders::kLbGpuParticleSimulate).sha256_text().utf8();
    if (result->simulate.empty() || root["shipped"].string() != std::string_view(shipped.get_data(), static_cast<std::size_t>(shipped.length())))
    {
        report(path + String(" was made for another version of this plugin; run LiberaFxConverter shaders --project again."));
        return nullptr;
    }
    auto error = draw::DescribeError{};
    if (gpu_payload::setProjectOperators(text, length, &error) != Result::Ok)
    {
        report(path + String(": ") + String::utf8(error.message.c_str()) + String("."));
        return nullptr;
    }
    return result;
}

} // namespace

auto current() -> std::shared_ptr<const Interpreter>
{
    auto* settings = ProjectSettings::get_singleton();
    const auto path = settings ? String(settings->get_setting(kLbInterpreterSetting, String())) : String();
    auto& shared = state();
    const auto guard = std::lock_guard<std::mutex>(shared.lock);
    if (path == shared.path) return shared.interpreter;
    shared.path = path;
    gpu_payload::setProjectOperators(nullptr, 0);
    shared.interpreter = path.is_empty() ? nullptr : read(path);
    return shared.interpreter;
}

auto failed(const Interpreter& interpreter, const String& message) -> String
{
    auto& shared = state();
    const auto guard = std::lock_guard<std::mutex>(shared.lock);
    auto told = message;
    for (auto index = std::size_t{}; index < interpreter.files.size(); ++index)
        told = told.replace(String("ERROR: ") + String::num_uint64(index + 1) + ":",
            String("ERROR: ") + String::utf8(interpreter.files[index].c_str()) + ", line ");
    if (shared.interpreter.get() != &interpreter) return told; // another player has reported it
    shared.interpreter.reset();
    gpu_payload::setProjectOperators(nullptr, 0);
    report(told);
    return told;
}

void note(const gpu_payload::NodePackUse& pack, const String& effect)
{
    if (!pack.changed) return;
    auto& shared = state();
    const auto guard = std::lock_guard<std::mutex>(shared.lock);
    if (shared.noted.insert(pack.id).second)
        UtilityFunctions::print("LIBERA FX: ", String::utf8(gpu_payload::nodePackNotice(pack, effect.utf8().get_data()).c_str()));
}

} // namespace liberafx::godot_adapter::project_shader
