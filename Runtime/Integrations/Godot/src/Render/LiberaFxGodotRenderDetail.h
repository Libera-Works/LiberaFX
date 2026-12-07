#pragma once

#include "LiberaFxGodotRender.h"
#include "LiberaFxParticleSprite.h"

#include <godot_cpp/classes/texture2d.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/string.hpp>
#include <godot_cpp/variant/variant.hpp>

#include <array>
#include <cstdint>

namespace liberafx::godot_adapter::render_detail {

auto readString(const godot::Dictionary& object, const char* key,
    godot::String& out, bool required = true) -> bool;
auto readNumber(const godot::Variant& value, double& out) -> bool;
auto readInteger(const godot::Dictionary& object, const char* key,
    std::int64_t& out) -> bool;
auto readArray(const godot::Dictionary& object, const char* key,
    godot::Array& out) -> bool;
auto sameId(const std::array<std::uint8_t, 16>& left,
    const std::uint8_t* right) -> bool;
auto toReal(double value, godot::real_t& out) -> bool;
auto makeWhiteTexture(bool radial = false) -> godot::Ref<godot::Texture2D>;

template<class Animation>
auto readAnimation(const godot::Variant& value,
                   const godot::Ref<godot::Texture2D>& texture,
                   Animation& out) -> Result
{
    if (value.get_type() == godot::Variant::NIL) {
        return Result::Ok;
    }
    if (value.get_type() != godot::Variant::DICTIONARY) {
        return Result::InvalidBinary;
    }
    auto object = godot::Dictionary{};
    object = value;
    auto versionValue = std::int64_t{};
    if (!readInteger(object, "version", versionValue) ||
        (versionValue != 1 && versionValue != 2)) {
        return Result::UnsupportedBinary;
    }
    out.version = static_cast<std::uint8_t>(versionValue);
    auto textureWidth = std::int64_t{};
    auto textureHeight = std::int64_t{};
    auto startFrame = std::int64_t{};
    auto endFrame = std::int64_t{};
    if (!readInteger(object, "textureWidth", textureWidth) ||
        !readInteger(object, "textureHeight", textureHeight) ||
        !readInteger(object, "startFrame", startFrame) ||
        !readInteger(object, "endFrame", endFrame) ||
        textureWidth < 1 || textureHeight < 1 ||
        textureWidth != texture->get_width() || textureHeight != texture->get_height() ||
        startFrame < 0 || endFrame < startFrame || endFrame >= 4096) {
        return Result::InvalidArgument;
    }
    out.textureWidth = static_cast<std::int32_t>(textureWidth);
    out.textureHeight = static_cast<std::int32_t>(textureHeight);
    out.startFrame = static_cast<std::uint32_t>(startFrame);
    out.endFrame = static_cast<std::uint32_t>(endFrame);

    auto fpsValue = object.get("fps", godot::Variant{});
    auto loopValue = object.get("loop", godot::Variant{});
    if (!readNumber(fpsValue, out.fps) || out.fps <= 0 ||
        loopValue.get_type() != godot::Variant::BOOL) {
        return Result::InvalidBinary;
    }
    out.loop = loopValue;
    auto cells = godot::Array{};
    auto frames = godot::Array{};
    if (!readArray(object, "cells", cells) || !readArray(object, "frames", frames) ||
        cells.is_empty() || cells.size() > 4096 ||
        frames.is_empty() || frames.size() > 4096 ||
        out.endFrame >= static_cast<std::uint32_t>(frames.size())) {
        return Result::InvalidBinary;
    }
    out.cells.reserve(static_cast<std::size_t>(cells.size()));
    for (auto index = 0; index < cells.size(); ++index) {
        if (cells[index].get_type() != godot::Variant::DICTIONARY) {
            return Result::InvalidBinary;
        }
        auto cellObject = godot::Dictionary{};
        cellObject = cells[index];
        auto x = std::int64_t{};
        auto y = std::int64_t{};
        auto width = std::int64_t{};
        auto height = std::int64_t{};
        if (!readInteger(cellObject, "x", x) || !readInteger(cellObject, "y", y) ||
            !readInteger(cellObject, "width", width) || !readInteger(cellObject, "height", height) ||
            x < 0 || y < 0 || width < 1 || height < 1 ||
            x + width > textureWidth || y + height > textureHeight) {
            return Result::InvalidBinary;
        }
        out.cells.emplace_back();
        auto& cell = out.cells.back();
        cell.width = static_cast<std::int32_t>(width);
        cell.height = static_cast<std::int32_t>(height);
        const auto readUv = [&cellObject](const char* key, double& target) {
            return readNumber(cellObject.get(key, godot::Variant{}), target);
        };
        if (!readUv("u", cell.uv[0]) || !readUv("v", cell.uv[1]) ||
            !readUv("uvWidth", cell.uv[2]) || !readUv("uvHeight", cell.uv[3]) ||
            cell.uv[0] < 0 || cell.uv[1] < 0 || cell.uv[2] <= 0 || cell.uv[3] <= 0 ||
            cell.uv[0] + cell.uv[2] > 1.000001 ||
            cell.uv[1] + cell.uv[3] > 1.000001) {
            return Result::InvalidBinary;
        }
    }

    out.frames.reserve(static_cast<std::size_t>(frames.size()));
    out.durations.reserve(static_cast<std::size_t>(frames.size()));
    for (auto index = 0; index < frames.size(); ++index) {
        if (frames[index].get_type() != godot::Variant::DICTIONARY) {
            return Result::InvalidBinary;
        }
        auto frameObject = godot::Dictionary{};
        frameObject = frames[index];
        auto cellIndex = std::int64_t{};
        auto duration = 0.0;
        if (!readInteger(frameObject, "cellIndex", cellIndex) ||
            !readNumber(frameObject.get("durationFrames", godot::Variant{}), duration) ||
            cellIndex < 0 || cellIndex >= cells.size() ||
            duration <= 0 || duration > 1'000'000) {
            return Result::InvalidBinary;
        }
        out.frames.emplace_back();
        out.frames.back().cellIndex = static_cast<std::uint32_t>(cellIndex);
        out.frames.back().durationFrames = duration;
        out.durations.push_back(duration);
    }
    if (out.version == 1) {
        return Result::Ok;
    }

    auto durationValue = object.get("durationFrames", godot::Variant{});
    auto order = std::int64_t{};
    if (!readNumber(durationValue, out.durationFrames) || out.durationFrames < 1 ||
        out.durationFrames > 4'096'000'000.0 ||
        !readInteger(object, "drawOrder", order) || order < 0 || order > 127) {
        return Result::InvalidBinary;
    }
    out.drawOrder = static_cast<std::int32_t>(order);
    auto keys = godot::Array{};
    if (!readArray(object, "keys", keys) || keys.size() > 256) {
        return Result::InvalidBinary;
    }
    out.keys.reserve(static_cast<std::size_t>(keys.size()));
    for (auto index = 0; index < keys.size(); ++index) {
        if (keys[index].get_type() != godot::Variant::DICTIONARY) {
            return Result::InvalidBinary;
        }
        auto keyObject = godot::Dictionary{};
        keyObject = keys[index];
        out.keys.emplace_back();
        auto& key = out.keys.back();
        if (!readNumber(keyObject.get("frame", godot::Variant{}), key.frame) ||
            !readNumber(keyObject.get("x", godot::Variant{}), key.x) ||
            !readNumber(keyObject.get("y", godot::Variant{}), key.y) ||
            !readNumber(keyObject.get("rotationDegrees", godot::Variant{}), key.rotationDegrees) ||
            !readNumber(keyObject.get("scaleX", godot::Variant{}), key.scaleX) ||
            !readNumber(keyObject.get("scaleY", godot::Variant{}), key.scaleY)) {
            return Result::InvalidBinary;
        }
        out.nativeKeys.push_back({key.frame, {key.x, key.y, key.rotationDegrees,
            key.scaleX, key.scaleY}});
    }
    return Result::Ok;
}

} // namespace liberafx::godot_adapter::render_detail
