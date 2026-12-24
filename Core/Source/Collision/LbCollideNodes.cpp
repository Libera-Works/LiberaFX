#include "LbCollideNodes.h"
#include <cmath>
#include <cstdint>

namespace liberafx::collide_node_detail
{
// The same steps, in the same order, as GpuCollideLowering.cs, so CPU and GPU particles bounce alike.
auto saturate(float value) noexcept -> float { return value < 0 ? 0 : (value > 1 ? 1 : value); }

auto collideShape(CollideShape shape, bool inside, CollideFloat3 position, CollideFloat3 velocity, CollideFloat3 settings,
    CollideFloat3 center, CollideFloat3 size) noexcept -> CollideResult
{
    const auto [normal, distance] = collideContact(shape, inside, position, center, size);
    const auto radius = std::fmax(settings.x, 0.0f);
    const auto bounce = std::fmax(settings.y, 0.0f);
    const auto friction = saturate(settings.z);
    auto result = CollideResult{position, velocity, 0};
    if (!(distance < radius))
    {
        return result;
    }
    result.hit = 1;
    result.position = add(position, scale(normal, radius - distance));
    const auto normalSpeed = dot(velocity, normal);
    if (normalSpeed < 0)
    {
        const auto tangent = sub(velocity, scale(normal, normalSpeed));
        result.velocity = sub(scale(tangent, 1.0f - friction), scale(normal, normalSpeed * bounce));
    }
    return result;
}

// Inputs: Position, Velocity (Float3), Radius, Bounce, Friction, then the shape: Plane Point, Normal (Float3);
// Sphere Center (Float3), Radius, Inside; Box Center, Half Size (Float3), Inside. Outputs Position, Velocity, Hit.
template <CollideShape Shape>
auto collide(CustomNodeInvocation& call) noexcept -> Result
{
    constexpr auto inputCount = Shape == CollideShape::Plane ? 7u : 8u;
    if (call.inputs == nullptr || call.outputs == nullptr || call.inputSlots == nullptr || call.outputSlots == nullptr ||
        call.inputCount != inputCount || call.outputCount != 3)
    {
        return Result::InvalidArgument;
    }
    for (auto input = 0u; input < inputCount; ++input)
    {
        for (auto lane = 0u; lane < call.inputSlots[input].words; ++lane)
        {
            if (!std::isfinite(call.inputs[input * 4 + lane]))
            {
                return Result::NonFinite;
            }
        }
    }
    const auto vector = [&call](unsigned input) { return CollideFloat3{call.inputs[input * 4], call.inputs[input * 4 + 1], call.inputs[input * 4 + 2]}; };
    const auto scalar = [&call](unsigned input) { return call.inputs[input * 4]; };
    const auto settings = CollideFloat3{scalar(2), scalar(3), scalar(4)};
    const auto size = Shape == CollideShape::Sphere ? CollideFloat3{scalar(6), 0, 0} : vector(6);
    const auto inside = Shape != CollideShape::Plane && scalar(7) >= 0.5f;
    const auto result = collideShape(Shape, inside, vector(0), vector(1), settings, vector(5), size);
    auto* position = call.outputs + call.outputSlots[0].offset;
    auto* velocity = call.outputs + call.outputSlots[1].offset;
    position[0] = result.position.x;
    position[1] = result.position.y;
    position[2] = result.position.z;
    velocity[0] = result.velocity.x;
    velocity[1] = result.velocity.y;
    velocity[2] = result.velocity.z;
    call.outputs[call.outputSlots[2].offset] = result.hit;
    return Result::Ok;
}

// Type ids 5e1d0167-7a1d-4e2b-9c3f-0000000000NN (Editor/Assets/Nodes/Collide{Plane,Sphere,Box}.json).
auto collideDescriptor(unsigned id, CollideShape shape, Result (*function)(CustomNodeInvocation&) noexcept) noexcept -> CustomNodeDescriptor
{
    auto descriptor = CustomNodeDescriptor{};
    const std::uint8_t prefix[] = {0x5e, 0x1d, 0x01, 0x67, 0x7a, 0x1d, 0x4e, 0x2b, 0x9c, 0x3f};
    for (auto index = 0u; index < 10; ++index)
    {
        descriptor.typeId[index] = prefix[index];
    }
    descriptor.typeId[15] = static_cast<std::uint8_t>(id);
    descriptor.abiVersion = 1;
    descriptor.reads = CustomNodeReads::Inputs;
    const std::uint8_t plane[] = {3, 3, 1, 1, 1, 3, 3};
    const std::uint8_t sphere[] = {3, 3, 1, 1, 1, 3, 1, 1};
    const std::uint8_t box[] = {3, 3, 1, 1, 1, 3, 3, 1};
    const auto* types = shape == CollideShape::Plane ? plane : (shape == CollideShape::Sphere ? sphere : box);
    descriptor.inputCount = shape == CollideShape::Plane ? 7 : 8;
    for (auto input = 0u; input < descriptor.inputCount; ++input)
    {
        descriptor.inputTypes[input] = types[input];
    }
    descriptor.outputCount = 3;
    descriptor.outputTypes[0] = 3;
    descriptor.outputTypes[1] = 3;
    descriptor.outputTypes[2] = 1;
    descriptor.function = function;
    return descriptor;
}

auto collideNodeDescriptors() noexcept -> const CollideNodeDescriptors&
{
    static const auto descriptors = CollideNodeDescriptors{collideDescriptor(1, CollideShape::Plane, collide<CollideShape::Plane>),
        collideDescriptor(2, CollideShape::Sphere, collide<CollideShape::Sphere>), collideDescriptor(3, CollideShape::Box, collide<CollideShape::Box>)};
    return descriptors;
}
} // namespace liberafx::collide_node_detail
