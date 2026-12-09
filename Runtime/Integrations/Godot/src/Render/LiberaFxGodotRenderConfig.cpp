#include "LiberaFxGodotRenderDetail.h"
#include "liberafx/LbRenderMath.h"
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/marshalls.hpp>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace liberafx::godot_adapter {

namespace render_detail {

auto readString(const godot::Dictionary& object, const char* key,
                godot::String& out, bool required) -> bool
{
    auto value = object.get(key, godot::Variant{});
    if (value.get_type() == godot::Variant::NIL && !required) {
        out = godot::String{};
        return true;
    }

    if (value.get_type() != godot::Variant::STRING) {
        return false;
    }
    out = value;
    return true;
}

auto readNumber(const godot::Variant& value, double& out) -> bool
{
    if (value.get_type() != godot::Variant::INT &&
        value.get_type() != godot::Variant::FLOAT) {
        return false;
    }
    out = value;
    return std::isfinite(out);
}

auto readInteger(const godot::Dictionary& object, const char* key,
                 std::int64_t& out) -> bool
{
    auto value = object.get(key, godot::Variant{});
    if (value.get_type() == godot::Variant::INT) {
        out = value;
        return true;
    }
    if (value.get_type() != godot::Variant::FLOAT) {
        return false;
    }
    auto number = 0.0;
    if (!readNumber(value, number) || std::trunc(number) != number ||
        number < static_cast<double>(std::numeric_limits<std::int64_t>::min()) ||
        number >= -static_cast<double>(std::numeric_limits<std::int64_t>::min())) {
        return false;
    }
    out = static_cast<std::int64_t>(number);
    return true;
}

auto readArray(const godot::Dictionary& object, const char* key,
               godot::Array& out) -> bool
{
    auto value = object.get(key, godot::Variant{});
    if (value.get_type() != godot::Variant::ARRAY) {
        return false;
    }
    out = value;
    return true;
}

auto sameId(const std::array<std::uint8_t, 16>& left,
            const std::uint8_t* right) -> bool
{
    return std::memcmp(left.data(), right, left.size()) == 0;
}

auto toReal(double value, godot::real_t& out) -> bool
{
    if (!std::isfinite(value) ||
        std::abs(value) > static_cast<double>(std::numeric_limits<godot::real_t>::max())) {
        return false;
    }
    out = static_cast<godot::real_t>(value);
    return std::isfinite(static_cast<double>(out));
}

auto makeWhiteTexture(bool radial) -> godot::Ref<godot::Texture2D>
{
    const auto size = radial ? 64 : 1;
    auto image = godot::Image::create_empty(size, size, false, godot::Image::FORMAT_RGBA8);
    image->fill(godot::Color(1, 1, 1, 1));
    if (radial) for (auto y = 0; y < size; ++y) for (auto x = 0; x < size; ++x) {
        const auto u = (x + .5) / size * 2 - 1, v = (y + .5) / size * 2 - 1;
        const auto alpha = std::clamp(1 - std::sqrt(u * u + v * v), 0.0, 1.0);
        image->set_pixel(x, y, godot::Color(1, 1, 1, alpha));
    }
    return godot::ImageTexture::create_from_image(image);
}

}

using render_detail::makeWhiteTexture;
using render_detail::readArray;
using render_detail::readInteger;
using render_detail::readNumber;
using render_detail::readString;

auto PackageRenderRenderer::readDraws(const std::vector<std::uint8_t>& bytes,
    const MeshBindings& meshBindings, const TextureBindings& textureBindings,
    const MaterialBindings& materialBindings,
    std::vector<Draw>& out, std::vector<CpuParticleDraw>* cpuParticles,
    const std::vector<GeneratedGpuDrawTexture>* generated) -> Result
{
    if (bytes.empty()) {
        return Result::Ok;
    }
    auto text = godot::String::utf8(reinterpret_cast<const char*>(bytes.data()),
        static_cast<std::int64_t>(bytes.size()));
    auto parsed = godot::JSON::parse_string(text);
    if (parsed.get_type() != godot::Variant::DICTIONARY) {
        return Result::InvalidBinary;
    }
    auto config = godot::Dictionary{};
    config = parsed;
    auto type = godot::String{};
    if (!readString(config, "type", type) || type != "render_config") {
        return Result::InvalidBinary;
    }
    auto nodes = godot::Array{};
    if (!readArray(config, "nodes", nodes) || nodes.size() > 128) {
        return Result::InvalidBinary;
    }
    auto cpuValue = config.get("cpuParticles", godot::Variant{});
    auto cpuNodes = godot::Array{};
    if (cpuValue.get_type() != godot::Variant::NIL) {
        if (cpuValue.get_type() != godot::Variant::ARRAY) {
            return Result::InvalidBinary;
        }
        cpuNodes = cpuValue;
    }
    if (cpuNodes.size() > 128) {
        return Result::InvalidBinary;
    }
    auto cpuVersion = 0.0;
    if ((config.has("cpuParticleVersion") || !cpuNodes.is_empty()) &&
        (!readNumber(config.get("cpuParticleVersion", godot::Variant{}), cpuVersion) || cpuVersion != 8))
    {
        // 8: sprites are quads drawn with a material (sprite-materials.md); prerelease, no older reader.
        return Result::UnsupportedBinary;
    }
    if (cpuParticles == nullptr && !cpuNodes.is_empty()) {
        return Result::UnsupportedBinary;
    }
    // A CPU model renderer carries an ordinary model draw: parse it with the draws, then hand it to its renderer.
    const auto directCount = nodes.size();
    for (auto index = 0; index < cpuNodes.size(); ++index) {
        if (cpuNodes[index].get_type() != godot::Variant::DICTIONARY) return Result::InvalidBinary;
        const auto item = godot::Dictionary(cpuNodes[index]);
        if (item.get("kind", godot::Variant{}) != godot::Variant("model")) continue;
        // A Procedural Model is drawn from its procedural scope: there is no model asset to read.
        if (item.get("proceduralModel", godot::Variant{}).get_type() != godot::Variant::NIL) continue;
        const auto modelValue = item.get("model", godot::Variant{});
        if (modelValue.get_type() != godot::Variant::DICTIONARY) return Result::InvalidBinary;
        // The model draw goes by the renderer's node id, the target of its generated textures.
        auto model = godot::Dictionary(modelValue).duplicate(true);
        model["nodeId"] = item.get("nodeId", godot::Variant{});
        if (item.has("materials"))
        {
            // The renderer's Material pin (an Engine Material) replaces the model's slots, textures and parameters.
            model["materials"] = item.get("materials", godot::Array{});
            model["textures"] = item.get("textures", godot::Array{});
            auto inputs = godot::Array{};
            const auto own = godot::Array(model.get("inputs", godot::Array{}));
            for (auto i = 0; i < own.size(); ++i)
                if (own[i].get_type() == godot::Variant::DICTIONARY &&
                    godot::Dictionary(own[i]).get("materialParameter", godot::Variant{}).get_type() == godot::Variant::NIL)
                    inputs.push_back(own[i]);
            const auto pin = item.get("inputs", godot::Array{});
            if (pin.get_type() != godot::Variant::ARRAY) return Result::InvalidBinary;
            for (auto i = 0; i < godot::Array(pin).size(); ++i)
            {
                if (godot::Array(pin)[i].get_type() != godot::Variant::DICTIONARY) return Result::InvalidBinary;
                auto input = godot::Dictionary(godot::Array(pin)[i]).duplicate(true);
                const auto parameterValue = input.get("materialParameter", godot::Variant{});
                if (parameterValue.get_type() != godot::Variant::DICTIONARY) return Result::InvalidBinary;
                auto parameter = godot::Dictionary(parameterValue);
                parameter["kind"] = static_cast<double>(input.get("width", 0)) == 1.0 ? "scalar" : "vector";
                input["materialParameter"] = parameter;
                inputs.push_back(input);
            }
            model["inputs"] = inputs;
        }
        else if (item.has("proceduralMaterial"))
        {
            return Result::UnsupportedBinary; // A Procedural Material colours Procedural Models only.
        }
        nodes.push_back(model);
    }
    auto draws = std::vector<Draw>{};
    draws.reserve(static_cast<std::size_t>(nodes.size()));
    for (auto index = 0; index < nodes.size(); ++index) {
        if (nodes[index].get_type() != godot::Variant::DICTIONARY) {
            return Result::InvalidBinary;
        }
        auto node = godot::Dictionary{};
        node = nodes[index];
        auto kind = godot::String{};
        auto idText = godot::String{};
        auto assetIdentity = godot::String{};
        if (!readString(node, "kind", kind) || !readString(node, "nodeId", idText) ||
            !readString(node, "assetPath", assetIdentity)) {
            return Result::InvalidBinary;
        }
        if (kind == "proceduralModel")
        {
            continue; // The procedural renderer validates and owns these draws.
        }
        // Sprites are CPU particle quads drawn with a material (sprite-materials.md); no sprite draw node.
        if (kind != "model" && kind != "ribbon") {
            return Result::UnsupportedBinary;
        }

        auto draw = Draw{};
        draw.ribbon = kind == "ribbon";
        if (!parseId(idText, draw.nodeId)) {
            return Result::InvalidBinary;
        }
        if (std::any_of(draws.begin(), draws.end(), [&draw](const auto& existing) {
            return existing.nodeId == draw.nodeId &&
                (existing.ribbon || draw.ribbon);
        }))
        {
            return Result::InvalidBinary;
        }
        auto idBytes = idText.utf8();
        draw.nodeName = idBytes.get_data();
        auto assetBytes = assetIdentity.utf8();
        draw.assetIdentity = assetBytes.get_data();
        if (draw.assetIdentity.empty() || draw.assetIdentity.size() > 512) {
            return Result::InvalidBinary;
        }
        if (generated)
        {
            for (const auto& binding : *generated)
            {
                if (binding.nodeId == draw.nodeId)
                {
                    draw.generatedTextures.push_back(binding);
                }
            }
        }
        auto resolvedBindings = textureBindings;
        const auto generatedMain = std::any_of(draw.generatedTextures.begin(), draw.generatedTextures.end(),
            [](const auto& binding) { return binding.mainTexture; });
        const auto isProceduralPlane = draw.ribbon &&
            (draw.assetIdentity == "builtin:procedural-texture" || draw.assetIdentity == "builtin:procedural-material");
        if (draw.assetIdentity == "builtin:generated-texture" || isProceduralPlane)
        {
            if (draw.assetIdentity == "builtin:generated-texture" && (!generatedMain || !draw.ribbon))
            {
                return Result::InvalidBinary;
            }
            auto image = godot::Image::create(1, 1, false, godot::Image::FORMAT_RGBA8);
            image->fill(godot::Color(1, 1, 1, 1));
            resolvedBindings[draw.assetIdentity] = godot::ImageTexture::create_from_image(image);
        }
        else if (generatedMain)
        {
            return Result::InvalidBinary;
        }
        if (draw.ribbon)
        {
            const auto procTex = node.get("proceduralTexture", godot::Variant{});
            if (procTex.get_type() == godot::Variant::STRING)
            {
                draw.proceduralTexture = static_cast<godot::String>(procTex).utf8().get_data();
            }
            const auto procMat = node.get("proceduralMaterial", godot::Variant{});
            if (procMat.get_type() == godot::Variant::STRING)
            {
                draw.proceduralMaterial = static_cast<godot::String>(procMat).utf8().get_data();
            }
            auto texture = resolvedBindings.find(draw.assetIdentity);
            if (texture == resolvedBindings.end() || !texture->second.is_valid() ||
                texture->second->get_width() <= 0 || texture->second->get_height() <= 0)
            {
                godot::UtilityFunctions::push_error(
                    godot::String("Ribbon texture is unbound or invalid: ") + assetIdentity);
                return Result::InvalidArgument;
            }
            auto error = godot::String{};
            if (!RibbonRenderer::prepare(node, texture->second, draw.ribbonDefinition, error))
            {
                godot::UtilityFunctions::push_error(error);
                return Result::InvalidBinary;
            }
            draw.ribbonTexture = texture->second;
            const auto materialsValue = node.get("materials", godot::Variant{});
            if (materialsValue.get_type() == godot::Variant::ARRAY)
            {
                auto materials = godot::Array{};
                materials = materialsValue;
                if (materials.size() > 1)
                {
                    return Result::InvalidBinary;
                }
                for (auto mIndex = 0; mIndex < materials.size(); ++mIndex)
                {
                    if (materials[mIndex].get_type() != godot::Variant::DICTIONARY) return Result::InvalidBinary;
                    auto mItem = godot::Dictionary{};
                    mItem = materials[mIndex];
                    auto slot = std::int64_t{};
                    auto identity = godot::String{};
                    if (!readInteger(mItem, "slot", slot) || slot != 0 ||
                        !readString(mItem, "path", identity) || identity.is_empty())
                    {
                        return Result::InvalidBinary;
                    }
                    auto foundMat = materialBindings.find(identity.utf8().get_data());
                    if (foundMat == materialBindings.end() || !foundMat->second.is_valid())
                    {
                        return Result::InvalidArgument;
                    }
                    draw.materials.emplace(0, foundMat->second);
                }
            }
            const auto hostMatIt = draw.materials.find(0);
            const auto shaderMat = hostMatIt != draw.materials.end()
                ? godot::Ref<godot::ShaderMaterial>(hostMatIt->second)
                : godot::Ref<godot::ShaderMaterial>{};
            const auto texturesValue = node.get("textures", godot::Variant{});
            if (texturesValue.get_type() == godot::Variant::ARRAY)
            {
                auto textures = godot::Array{};
                textures = texturesValue;
                for (auto tIndex = 0; tIndex < textures.size(); ++tIndex)
                {
                    if (textures[tIndex].get_type() != godot::Variant::DICTIONARY) return Result::InvalidBinary;
                    auto tItem = godot::Dictionary{};
                    tItem = textures[tIndex];
                    auto tSlot = std::int64_t{};
                    auto tName = godot::String{};
                    auto tPath = godot::String{};
                    if (!readInteger(tItem, "slot", tSlot) || tSlot != 0 ||
                        !readString(tItem, "name", tName) || tName.is_empty() ||
                        !readString(tItem, "path", tPath))
                    {
                        return Result::InvalidBinary;
                    }
                    if (tPath.is_empty()) continue;
                    auto foundTex = textureBindings.find(tPath.utf8().get_data());
                    if (foundTex == textureBindings.end() || !foundTex->second.is_valid()) return Result::InvalidArgument;
                    if (shaderMat.is_null()) return Result::InvalidArgument;
                    Draw::Parameter param{};
                    param.slot = 0;
                    param.name = godot::StringName(tName);
                    param.texture = foundTex->second;
                    param.type = godot::Variant::OBJECT;
                    draw.parameters.push_back(std::move(param));
                }
            }
            const auto inputsValue = node.get("inputs", godot::Variant{});
            if (inputsValue.get_type() == godot::Variant::ARRAY)
            {
                auto inputs = godot::Array{};
                inputs = inputsValue;
                for (auto iIndex = 0; iIndex < inputs.size(); ++iIndex)
                {
                    if (inputs[iIndex].get_type() != godot::Variant::DICTIONARY) return Result::InvalidBinary;
                    auto iItem = godot::Dictionary{};
                    iItem = inputs[iIndex];
                    const auto matParamVar = iItem.get("materialParameter", godot::Variant{});
                    if (matParamVar.get_type() != godot::Variant::DICTIONARY) continue;
                    if (shaderMat.is_null()) return Result::InvalidArgument;
                    auto mp = godot::Dictionary{};
                    mp = matParamVar;
                    auto mpSlot = std::int64_t{};
                    auto mpName = godot::String{};
                    if (!readInteger(mp, "slot", mpSlot) || mpSlot != 0 ||
                        !readString(mp, "name", mpName) || mpName.is_empty())
                    {
                        return Result::InvalidBinary;
                    }
                    auto width = std::int64_t{};
                    auto component = std::int64_t{};
                    if (!readInteger(iItem, "width", width) || (width != 1 && width != 4) ||
                        !readInteger(iItem, "sourceComponent", component) ||
                        component < 0 || component > 4 - width)
                    {
                        return Result::InvalidBinary;
                    }
                    auto defaults = godot::Array{};
                    if (!readArray(iItem, "defaults", defaults) || defaults.size() != width)
                    {
                        return Result::InvalidBinary;
                    }
                    Draw::Parameter param{};
                    param.slot = 0;
                    param.name = godot::StringName(mpName);
                    param.input.width = static_cast<std::uint8_t>(width);
                    param.input.sourceComponent = static_cast<std::uint8_t>(component);
                    for (auto lane = 0; lane < defaults.size(); ++lane)
                    {
                        if (!readNumber(defaults[lane], param.input.defaults[lane]))
                        {
                            return Result::InvalidBinary;
                        }
                    }
                    const auto srcVar = iItem.get("sourceNodeId", godot::Variant{});
                    if (srcVar.get_type() == godot::Variant::STRING)
                    {
                        if (!parseId(static_cast<godot::String>(srcVar), param.input.sourceNodeId))
                        {
                            return Result::InvalidBinary;
                        }
                        param.input.connected = true;
                    }
                    param.type = width == 1 ? godot::Variant::FLOAT : godot::Variant::VECTOR4;
                    draw.parameters.push_back(std::move(param));
                }
            }
            draws.push_back(std::move(draw));
            continue;
        }
        const auto boundMesh = meshBindings.find(draw.assetIdentity);
        if (boundMesh == meshBindings.end() || !boundMesh->second.is_valid()) {
            return Result::InvalidArgument;
        }
        if (node.get("spriteAnimation", godot::Variant{}).get_type() !=
            godot::Variant::NIL) {
            return Result::UnsupportedBinary;
        }

        auto billboard = node.get("billboard", false);
        if (billboard.get_type() != godot::Variant::BOOL) {
            return Result::InvalidBinary;
        }
        if (static_cast<bool>(billboard)) {
            return Result::UnsupportedBinary;
        }
        auto rotationConvention = godot::String{};
        if (!readString(node, "rotationConvention", rotationConvention, false)) {
            return Result::InvalidBinary;
        }
        if (!rotationConvention.is_empty() && rotationConvention != "liberafx-world") {
            return Result::UnsupportedBinary;
        }

        auto materials = godot::Array{};
        auto textures = godot::Array{};
        if (!readArray(node, "materials", materials) ||
            !readArray(node, "textures", textures)) {
            return Result::InvalidBinary;
        }
        if (materials.size() > 128 || textures.size() > 256) {
            return Result::InvalidBinary;
        }
        auto mesh = meshBindings.at(draw.assetIdentity);
        auto hasSlot = [&mesh](std::int64_t slot) {
            return mesh.is_valid() && slot >= 0 && slot < mesh->get_surface_count();
        };
        for (auto materialIndex = 0; materialIndex < materials.size(); ++materialIndex) {
            if (materials[materialIndex].get_type() != godot::Variant::DICTIONARY) {
                return Result::InvalidBinary;
            }
            auto item = godot::Dictionary{};
            item = materials[materialIndex];
            auto slot = std::int64_t{};
            auto identity = godot::String{};
            if (!readInteger(item, "slot", slot) || !hasSlot(slot) ||
                !readString(item, "path", identity) || identity.is_empty()) {
                return Result::InvalidBinary;
            }
            auto material = materialBindings.find(identity.utf8().get_data());
            if (material == materialBindings.end() || !material->second.is_valid()) {
                return Result::InvalidArgument;
            }
            if (!draw.materials.emplace(static_cast<std::int32_t>(slot), material->second).second) {
                return Result::InvalidBinary;
            }
        }
        const auto addParameter = [&](const godot::Dictionary& item, Input input,
                                      const godot::Ref<godot::Texture2D>& texture) -> Result {
            auto slot = std::int64_t{};
            auto association = std::int64_t{};
            auto index = std::int64_t{};
            auto name = godot::String{};
            if (!readInteger(item, "slot", slot) || !hasSlot(slot) ||
                !readInteger(item, "association", association) || !readInteger(item, "index", index) ||
                !readString(item, "name", name) || name.is_empty()) {
                return Result::InvalidBinary;
            }
            if (association != 2 || index != -1) {
                return Result::UnsupportedBinary;
            }
            auto surface = static_cast<std::int32_t>(slot);
            auto override = draw.materials.find(surface);
            auto material = override != draw.materials.end()
                ? override->second : mesh->surface_get_material(surface);
            auto shaderMaterial = godot::Ref<godot::ShaderMaterial>(material);
            if (shaderMaterial.is_null()) {
                return Result::InvalidArgument;
            }
            auto shader = shaderMaterial->get_shader();
            if (shader.is_null() || shader->get_mode() != godot::Shader::MODE_SPATIAL) {
                return Result::InvalidArgument;
            }
            auto type = godot::Variant::NIL;
            auto uniforms = shader->get_shader_uniform_list();
            for (auto i = 0; i < uniforms.size(); ++i) {
                auto uniform = godot::Dictionary{};
                uniform = uniforms[i];
                auto uniformName = uniform.get("name", godot::Variant{});
                auto uniformType = uniform.get("type", godot::Variant{});
                if ((uniformName.get_type() == godot::Variant::STRING ||
                        uniformName.get_type() == godot::Variant::STRING_NAME) &&
                    uniformType.get_type() == godot::Variant::INT &&
                    static_cast<godot::String>(uniformName) == name) {
                    type = static_cast<godot::Variant::Type>(static_cast<std::int64_t>(uniformType));
                    break;
                }
            }
            if ((texture.is_valid() && type != godot::Variant::OBJECT) ||
                (!texture.is_valid() && input.width == 1 && type != godot::Variant::FLOAT) ||
                (!texture.is_valid() && input.width == 4 && type != godot::Variant::VECTOR4 &&
                    type != godot::Variant::COLOR)) {
                return Result::InvalidArgument;
            }
            auto uniformName = godot::StringName(name);
            if (std::any_of(draw.parameters.begin(), draw.parameters.end(), [&](const auto& parameter) {
                return parameter.slot == surface && parameter.name == uniformName;
            })) {
                return Result::InvalidBinary;
            }
            draw.materials.try_emplace(surface, material);
            draw.parameters.push_back({surface, uniformName, input, texture, type});
            return Result::Ok;
        };
        for (auto textureIndex = 0; textureIndex < textures.size(); ++textureIndex) {
            if (textures[textureIndex].get_type() != godot::Variant::DICTIONARY) {
                return Result::InvalidBinary;
            }
            auto item = godot::Dictionary{};
            item = textures[textureIndex];
            auto identity = godot::String{};
            if (!readString(item, "path", identity)) {
                return Result::InvalidBinary;
            }
            if (identity.is_empty()) {
                continue;
            }
            auto texture = textureBindings.find(identity.utf8().get_data());
            if (texture == textureBindings.end() || !texture->second.is_valid()) {
                return Result::InvalidArgument;
            }
            auto result = addParameter(item, {}, texture->second);
            if (result != Result::Ok) {
                return result;
            }
        }

        for (const auto& binding : draw.generatedTextures)
        {
            if (binding.mainTexture)
            {
                continue;
            }
            auto item = godot::Dictionary{};
            item["slot"] = binding.slot;
            item["name"] = binding.name;
            item["association"] = binding.association;
            item["index"] = binding.index;
            auto image = godot::Image::create(1, 1, false, godot::Image::FORMAT_RGBA8);
            image->fill(godot::Color(1, 1, 1, 1));
            const auto result = addParameter(item, {}, godot::ImageTexture::create_from_image(image));
            if (result != Result::Ok)
            {
                return result;
            }
        }
        auto inputs = godot::Array{};
        if (!readArray(node, "inputs", inputs) || inputs.size() > 256) {
            return Result::InvalidBinary;
        }
        auto hasPosition = false;
        auto hasRotation = false;
        auto hasScale = false;
        for (auto inputIndex = 0; inputIndex < inputs.size(); ++inputIndex) {
            if (inputs[inputIndex].get_type() != godot::Variant::DICTIONARY) {
                return Result::InvalidBinary;
            }
            auto inputObject = godot::Dictionary{};
            inputObject = inputs[inputIndex];
            auto inputName = godot::String{};
            if (!readString(inputObject, "id", inputName)) {
                return Result::InvalidBinary;
            }
            auto widthValue = std::int64_t{};
            auto componentValue = std::int64_t{};
            if (!readInteger(inputObject, "width", widthValue) ||
                !readInteger(inputObject, "sourceComponent", componentValue) ||
                widthValue < 1 || widthValue > 4 || componentValue < 0 ||
                componentValue > 4 - widthValue) {
                return Result::InvalidBinary;
            }
            auto defaults = godot::Array{};
            if (!readArray(inputObject, "defaults", defaults) ||
                defaults.size() != widthValue) {
                return Result::InvalidBinary;
            }
            auto input = Input{};
            input.width = static_cast<std::uint8_t>(widthValue);
            input.sourceComponent = static_cast<std::uint8_t>(componentValue);
            for (auto lane = 0; lane < defaults.size(); ++lane) {
                if (!readNumber(defaults[lane], input.defaults[lane])) {
                    return Result::InvalidBinary;
                }
            }
            auto sourceValue = inputObject.get("sourceNodeId", godot::Variant{});
            if (sourceValue.get_type() == godot::Variant::STRING) {
                auto sourceText = godot::String{};
                sourceText = sourceValue;
                if (!parseId(sourceText, input.sourceNodeId)) {
                    return Result::InvalidBinary;
                }
                input.connected = true;
            } else if (sourceValue.get_type() != godot::Variant::NIL) {
                return Result::InvalidBinary;
            }
            auto parameter = inputObject.get("materialParameter", godot::Variant{});
            if (parameter.get_type() != godot::Variant::NIL) {
                if (parameter.get_type() != godot::Variant::DICTIONARY) {
                    return Result::InvalidBinary;
                }
                auto item = godot::Dictionary{};
                item = parameter;
                auto kind = godot::String{};
                if (!readString(item, "kind", kind) ||
                    !((kind == "scalar" && input.width == 1) || (kind == "vector" && input.width == 4))) {
                    return Result::InvalidBinary;
                }
                auto result = addParameter(item, input, {});
                if (result != Result::Ok) {
                    return result;
                }
                continue;
            }

            auto target = static_cast<Input*>(nullptr);
            auto expectedWidth = 0;
            if (inputName == "position") {
                target = &draw.position; expectedWidth = 3; hasPosition = true;
            } else if (inputName == "rotation") {
                target = &draw.rotation; expectedWidth = 3; hasRotation = true;
            } else if (inputName == "scale") {
                target = &draw.scale; expectedWidth = 3; hasScale = true;
            } else if (inputName == "tint") {
                // Models take no tint; only the unconnected white default is accepted.
                if (input.width != 4 || input.connected ||
                    input.defaults != std::array<double, 4>{1, 1, 1, 1}) {
                    return Result::UnsupportedBinary;
                }
                continue;
            } else {
                return Result::UnsupportedBinary;
            }
            if (target == nullptr || input.width != expectedWidth ||
                target->width != 0) {
                return Result::InvalidBinary;
            }
            *target = input;
        }
        if (!hasPosition || !hasRotation || !hasScale) {
            return Result::InvalidBinary;
        }
        if (!draw.scale.width) {
            draw.scale.width = 3;
            draw.scale.defaults = {1, 1, 1, 0};
        }
        draws.push_back(std::move(draw));
    }
    auto modelDraws = std::vector<Draw>{};
    for (auto index = directCount; index < nodes.size(); ++index) {
        auto id = std::array<std::uint8_t, 16>{};
        if (!parseId(godot::String(godot::Dictionary(nodes[index]).get("nodeId", godot::String{})), id)) return Result::InvalidBinary;
        const auto found = std::find_if(draws.begin(), draws.end(), [&id](const auto& draw) { return draw.nodeId == id; });
        if (found == draws.end() || found->ribbon) return Result::InvalidBinary;
        modelDraws.push_back(std::move(*found));
        draws.erase(found);
    }
    auto particleDraws = std::vector<CpuParticleDraw>{};
    if (cpuParticles != nullptr) {
        particleDraws.reserve(static_cast<std::size_t>(cpuNodes.size()));
        auto nextModel = std::size_t{};
        for (auto index = 0; index < cpuNodes.size(); ++index) {
            if (cpuNodes[index].get_type() != godot::Variant::DICTIONARY) {
                return Result::InvalidBinary;
            }
            auto item = godot::Dictionary{};
            item = cpuNodes[index];
            if (item.get("kind", godot::Variant{}) == godot::Variant("metaball")) {
                auto draw = CpuParticleDraw{};
                auto result = readCpuMetaball(item, draw);
                if (result != Result::Ok) return result;
                draw.metaball = true;
                if (std::any_of(draws.begin(), draws.end(), [&draw](const auto& existing) { return existing.nodeId == draw.nodeId; }))
                    return Result::InvalidBinary;
                particleDraws.push_back(std::move(draw));
                continue;
            }
            if (item.get("kind", godot::Variant{}) == godot::Variant("model")) {
                auto draw = CpuParticleDraw{};
                auto result = readCpuModel(item, draw);
                if (result != Result::Ok) return result;
                draw.model = true;
                if (draw.proceduralModel.empty())
                {
                    if (nextModel >= modelDraws.size()) return Result::InvalidBinary;
                    draw.modelDraw = std::move(modelDraws[nextModel++]);
                }
                if (std::any_of(draws.begin(), draws.end(), [&draw](const auto& existing) { return existing.nodeId == draw.nodeId; }))
                    return Result::InvalidBinary;
                particleDraws.push_back(std::move(draw));
                continue;
            }
            auto draw = CpuParticleDraw{};
            const auto result = readCpuSprite(item, textureBindings, materialBindings, draw);
            if (result != Result::Ok) return result;
            if (std::any_of(draws.begin(), draws.end(), [&draw](const auto& existing) { return existing.nodeId == draw.nodeId; }))
                return Result::InvalidBinary;
            particleDraws.push_back(std::move(draw));
        }
    }
    out = std::move(draws);
    if (cpuParticles != nullptr) {
        *cpuParticles = std::move(particleDraws);
    }
    return Result::Ok;
}

// A CPU metaball renderer: its Render Graph (position, radius, weight, color) and Marching Cubes settings.
auto PackageRenderRenderer::readCpuMetaball(const godot::Dictionary& item, CpuParticleDraw& draw) -> Result
{
    auto idText = godot::String{};
    auto renderGraphText = godot::String{};
    if (!readString(item, "nodeId", idText) || !parseId(idText, draw.nodeId) ||
        !readString(item, "renderGraph", renderGraphText) || renderGraphText.is_empty()) {
        return Result::InvalidBinary;
    }
    draw.nodeName = idText.utf8().get_data();
    const auto graphBytes = godot::Marshalls::get_singleton()->base64_to_raw(renderGraphText);
    if (graphBytes.is_empty() ||
        RenderGraphProgram::load(graphBytes.ptr(), static_cast<std::size_t>(graphBytes.size()), draw.renderGraph) != Result::Ok) {
        return Result::InvalidBinary;
    }
    const char* ids[] = {"position", "radius", "weight", "color"};
    const std::uint8_t widths[] = {3, 1, 1, 4};
    for (auto slot = 0u; slot < 4; ++slot) {
        const auto found = draw.renderGraph->find(ids[slot]);
        if (found < 0 || draw.renderGraph->output(static_cast<std::size_t>(found))->width != widths[slot]) {
            return Result::InvalidBinary;
        }
        draw.renderSlots[slot] = draw.renderGraph->output(static_cast<std::size_t>(found))->offset;
    }
    double iso = 0.5, voxel = 0.1, maxRes = 48.0;
    if (item.has("isoLevel") && !readNumber(item, "isoLevel", iso)) return Result::InvalidBinary;
    if (item.has("voxelSize") && !readNumber(item, "voxelSize", voxel)) return Result::InvalidBinary;
    if (item.has("maxGridResolution") && !readNumber(item, "maxGridResolution", maxRes)) return Result::InvalidBinary;
    draw.metaballIsoLevel = static_cast<float>(std::clamp(iso, 0.01, 100.0));
    draw.metaballVoxelSize = static_cast<float>(std::clamp(voxel, 0.005, 100.0));
    draw.metaballMaxGridResolution = static_cast<std::int32_t>(std::clamp(maxRes, 8.0, 96.0));
    const auto rowValues = item.get("drawMatrixRowNodeIds", godot::Variant{});
    if (rowValues.get_type() != godot::Variant::NIL) {
        if (rowValues.get_type() != godot::Variant::ARRAY) return Result::InvalidBinary;
        const auto rows = godot::Array(rowValues);
        if (rows.size() != 4) return Result::InvalidBinary;
        for (auto row = 0; row < 4; ++row) {
            auto id = std::array<std::uint8_t, 16>{};
            if (rows[row].get_type() != godot::Variant::STRING || !parseId(rows[row], id)) return Result::InvalidBinary;
            draw.drawRows.push_back(id);
        }
    }
    return Result::Ok;
}

// A CPU model renderer: its Render Graph (position, axes, scale, color) and Draw Matrix rows.
auto PackageRenderRenderer::readCpuModel(const godot::Dictionary& item, CpuParticleDraw& draw) -> Result
{
    auto idText = godot::String{};
    auto renderGraphText = godot::String{};
    if (!readString(item, "nodeId", idText) || !parseId(idText, draw.nodeId) ||
        !readString(item, "renderGraph", renderGraphText) || renderGraphText.is_empty()) {
        return Result::InvalidBinary;
    }
    draw.nodeName = idText.utf8().get_data();
    const auto graphBytes = godot::Marshalls::get_singleton()->base64_to_raw(renderGraphText);
    if (graphBytes.is_empty() ||
        RenderGraphProgram::load(graphBytes.ptr(), static_cast<std::size_t>(graphBytes.size()), draw.renderGraph) != Result::Ok) {
        return Result::InvalidBinary;
    }
    const auto procedural = item.get("proceduralModel", godot::Variant{});
    if (procedural.get_type() != godot::Variant::NIL)
    {
        // The procedural scope's mesh, coloured by its Procedural Material (or white).
        if (procedural.get_type() != godot::Variant::STRING || godot::String(procedural).is_empty() || item.has("materials"))
            return Result::InvalidBinary;
        draw.proceduralModel = godot::String(procedural).utf8().get_data();
        const auto material = item.get("proceduralMaterial", godot::Variant{});
        if (material.get_type() == godot::Variant::STRING) draw.proceduralMaterial = godot::String(material).utf8().get_data();
        else if (material.get_type() != godot::Variant::NIL) return Result::InvalidBinary;
    }
    const char* ids[] = {"position", "xAxis", "yAxis", "zAxis", "scale", "color"};
    const std::uint8_t widths[] = {3, 3, 3, 3, 3, 4};
    for (auto slot = 0u; slot < 6; ++slot) {
        const auto found = draw.renderGraph->find(ids[slot]);
        if (found < 0 || draw.renderGraph->output(static_cast<std::size_t>(found))->width != widths[slot]) {
            return Result::InvalidBinary;
        }
        draw.renderSlots[slot] = draw.renderGraph->output(static_cast<std::size_t>(found))->offset;
    }
    const auto rowValues = item.get("drawMatrixRowNodeIds", godot::Variant{});
    if (rowValues.get_type() != godot::Variant::NIL) {
        if (rowValues.get_type() != godot::Variant::ARRAY) return Result::InvalidBinary;
        const auto rows = godot::Array(rowValues);
        if (rows.size() != 4) return Result::InvalidBinary;
        for (auto row = 0; row < 4; ++row) {
            auto id = std::array<std::uint8_t, 16>{};
            if (rows[row].get_type() != godot::Variant::STRING || !parseId(godot::String(rows[row]), id)) return Result::InvalidBinary;
            draw.drawRows.push_back(id);
        }
    }
    return Result::Ok;
}

// A CPU sprite (cpuParticleVersion 8): its Render Graph (position, right, up, size, color), its
// material (sprite-materials.md), its sprite timeline and frame blending, and its Draw Matrix rows.
auto PackageRenderRenderer::readCpuSprite(const godot::Dictionary& item, const TextureBindings& textureBindings,
    const MaterialBindings& materialBindings, CpuParticleDraw& draw) -> Result
{
    auto idText = godot::String{};
    auto blendMode = godot::String{};
    auto scale = 0.0;
    auto renderGraphText = godot::String{};
    if (!readString(item, "nodeId", idText) || !parseId(idText, draw.nodeId) ||
        !readString(item, "blendMode", blendMode) || (blendMode != "Alpha" && blendMode != "Additive") ||
        !readNumber(item.get("drawScale", godot::Variant{}), scale) || scale <= 0 ||
        scale > static_cast<double>(std::numeric_limits<godot::real_t>::max()) ||
        !readString(item, "renderGraph", renderGraphText) || renderGraphText.is_empty())
    {
        return Result::InvalidBinary;
    }
    draw.nodeName = idText.utf8().get_data();
    draw.drawScale = scale;
    const auto graphBytes = godot::Marshalls::get_singleton()->base64_to_raw(renderGraphText);
    if (graphBytes.is_empty() ||
        RenderGraphProgram::load(graphBytes.ptr(), static_cast<std::size_t>(graphBytes.size()), draw.renderGraph) != Result::Ok)
    {
        return Result::InvalidBinary;
    }
    const char* ids[] = {"position", "right", "up", "size", "color"};
    const std::uint8_t widths[] = {3, 3, 3, 2, 4};
    for (auto slot = 0u; slot < 5; ++slot)
    {
        const auto found = draw.renderGraph->find(ids[slot]);
        if (found < 0 || draw.renderGraph->output(static_cast<std::size_t>(found))->width != widths[slot]) return Result::InvalidBinary;
        draw.renderSlots[slot] = draw.renderGraph->output(static_cast<std::size_t>(found))->offset;
    }
    if (readParticleSprite(item.get("spriteAnimation", godot::Variant{}), draw.hasSpriteAnimation, draw.spriteAnimation) != Result::Ok)
        return Result::InvalidBinary;
    const auto frameBlend = item.get("frameBlend", false);
    if (frameBlend.get_type() != godot::Variant::BOOL) return Result::InvalidBinary;
    draw.frameBlend = frameBlend;
    const auto result = prepareSpriteMaterial(item, textureBindings, materialBindings, draw.material);
    if (result != Result::Ok) return result;
    draw.proceduralMaterial = draw.material.procedural;
    if (item.has("materialCustomSlots"))
    {
        const auto rawSlots = item.get("materialCustomSlots", godot::Variant{});
        if (rawSlots.get_type() != godot::Variant::ARRAY || draw.proceduralMaterial.empty()) return Result::InvalidBinary;
        const auto slots = static_cast<godot::Array>(rawSlots);
        if (slots.size() < 16 || slots.size() > 1000000) return Result::InvalidBinary;
        for (auto lane = 0; lane < slots.size(); ++lane)
        {
            auto source = 0.0;
            if (!readNumber(slots[lane], source) || source < 0 || source >= 1000000 || source != std::floor(source)) return Result::InvalidBinary;
            draw.materialCustomSlots.push_back(static_cast<std::uint32_t>(source));
        }
    }
    const auto rowValues = item.get("drawMatrixRowNodeIds", godot::Variant{});
    if (rowValues.get_type() != godot::Variant::NIL)
    {
        if (rowValues.get_type() != godot::Variant::ARRAY) return Result::InvalidBinary;
        const auto rows = godot::Array(rowValues);
        if (rows.size() != 4) return Result::InvalidBinary;
        for (auto row = 0; row < 4; ++row)
        {
            auto id = std::array<std::uint8_t, 16>{};
            if (rows[row].get_type() != godot::Variant::STRING || !parseId(godot::String(rows[row]), id)) return Result::InvalidBinary;
            draw.drawRows.push_back(id);
        }
    }
    return Result::Ok;
}

auto PackageRenderRenderer::prepareSpriteMaterial(const godot::Dictionary& renderer, const TextureBindings& textureBindings,
    const MaterialBindings& materialBindings, sprites::MaterialChoice& choice) -> Result
{
    return sprites::readMaterial(renderer,
        [&](const godot::String& path) {
            const auto found = textureBindings.find(path.utf8().get_data());
            return found == textureBindings.end() ? godot::Ref<godot::Texture2D>{} : found->second;
        },
        [&](const godot::String& path) {
            const auto found = materialBindings.find(path.utf8().get_data());
            return found == materialBindings.end() ? godot::Ref<godot::Material>{} : found->second;
        }, choice);
}

auto PackageRenderRenderer::parseId(const godot::String& text,
    std::array<std::uint8_t, 16>& id) -> bool
{
    if (text.length() != 36) {
        return false;
    }
    auto digit = 0u;
    for (auto index = 0; index < 36; ++index) {
        auto character = text[index];
        if (index == 8 || index == 13 || index == 18 || index == 23) {
            if (character != '-') {
                return false;
            }
            continue;
        }
        auto value = character >= '0' && character <= '9' ? character - '0' :
            character >= 'a' && character <= 'f' ? character - 'a' + 10 :
            character >= 'A' && character <= 'F' ? character - 'A' + 10 : 16;
        if (value >= 16) {
            return false;
        }
        id[digit / 2] |= static_cast<std::uint8_t>(value << (digit % 2 == 0 ? 4 : 0));
        ++digit;
    }
    return digit == 32;
}

auto PackageRenderRenderer::uuidString(const std::uint8_t* bytes) -> godot::String
{
    static constexpr char digits[] = "0123456789abcdef";
    auto text = std::array<char, 37>{};
    auto output = std::size_t{};
    for (auto index = 0u; index < 16; ++index) {
        if (index == 4 || index == 6 || index == 8 || index == 10) {
            text[output++] = '-';
        }
        text[output++] = digits[bytes[index] >> 4];
        text[output++] = digits[bytes[index] & 0x0f];
    }
    return godot::String::utf8(text.data());
}


} // namespace liberafx::godot_adapter
