#pragma once

// A render configuration that a test has as JSON: the block that the converter makes of it, and what Core reads from that.
#include "../Package/PackageBlockEncoder.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

#include <cstdint>
#include <stdexcept>
#include <string>

namespace liberafx::draw::test {

// What the writer refuses never becomes a block: then the result is the writer's.
inline auto describe(const std::string& text, RenderDescription& out, DescribeError* error = nullptr, bool preview = false, std::uint32_t featureLevel = 0) -> Result
{
    try
    {
        const auto block = blocks::test::drawBlock(text);
        return describeRender(block.data(), block.size(), out, preview, error, featureLevel);
    }
    catch (const std::runtime_error& refused)
    {
        if (error) *error = {Result::InvalidBinary, refused.what()};
        return Result::InvalidBinary;
    }
}

} // namespace liberafx::draw::test
