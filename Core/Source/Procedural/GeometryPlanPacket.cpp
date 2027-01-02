#include "GeometryPlanInternal.h"
#include <limits>
#include <new>

namespace liberafx::geometry_plan {

static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559, "a packet holds IEEE 754 floats");

// Reads little-endian words one by one, so neither the alignment nor the byte order of the machine matters.
struct Words {
    const std::uint8_t* bytes;
    std::size_t left;
    bool ok = true;
    void read(std::uint32_t& value)
    {
        if (!ok || left < 4)
        {
            ok = false;
            return;
        }
        value = static_cast<std::uint32_t>(bytes[0]) | static_cast<std::uint32_t>(bytes[1]) << 8 |
            static_cast<std::uint32_t>(bytes[2]) << 16 | static_cast<std::uint32_t>(bytes[3]) << 24;
        bytes += 4;
        left -= 4;
    }
    void read(float& value)
    {
        auto bits = std::uint32_t{};
        read(bits);
        auto number = 0.0f; // copied through a local: GCC 13 warns about memcpy into the elements of a small array
        std::memcpy(&number, &bits, sizeof(number));
        value = number;
    }
    void read(std::int32_t& value)
    {
        auto bits = std::uint32_t{};
        read(bits);
        std::memcpy(&value, &bits, sizeof(value));
    }
    template<typename Enum, typename = std::enable_if_t<std::is_enum<Enum>::value>>
    void read(Enum& value)
    {
        auto number = std::uint32_t{};
        read(number);
        value = static_cast<Enum>(number);
    }
    template<typename T, std::size_t size>
    void read(T (&values)[size])
    {
        for (auto& value : values)
        {
            read(value);
        }
    }
    template<typename... T>
    void all(T&... values) { (read(values), ...); }
};

// Converter/Cpu/GeometryPlanWriter.cs writes the same fields in the same order; Core/tests/Procedural/GeometryPlanPacketFixture.h
// is a packet with another value in every field, which both sides are tested with.
static auto readStep(Words& words, std::uint32_t index, Step& step) -> Problem
{
    step = {};
    words.all(step.operation, step.inputCount);
    if (!words.ok || step.operation > Operation::PointSet)
    {
        return Problem::Packet;
    }
    if (step.inputCount > kLbMaxGeometryInputs)
    {
        return Problem::Order;
    }
    for (auto i = 0u; i < step.inputCount; ++i)
    {
        words.read(step.inputs[i]);
        if (words.ok && step.inputs[i] >= index)
        {
            return Problem::Order;
        }
    }
    words.all(step.group, step.invertGroup);
    if (step.operation == Operation::Shape)
    {
        auto& d = step.shape;
        words.all(d.version, d.shape, d.segmentsU, d.segmentsV, d.size, d.innerRadius, d.sweepDegrees, d.turns, d.tubeRadius,
            d.pivotMode, d.flags, d.pivot, d.maxVertices, d.maxTriangles, d.pivotVertex, d.reserved);
    }
    else if (step.operation == Operation::Modifier)
    {
        auto& m = step.modifier;
        words.all(m.kind, m.axis, m.flags, m.count, m.seed, m.smoothBelow, m.reserved1, m.reserved2, m.values);
    }
    else if (step.operation == Operation::Group)
    {
        auto& r = step.rule;
        words.all(r.domain, r.test, r.combine, r.invert, r.animated, r.minimum, r.maximum, r.direction, r.angleDegrees,
            r.first, r.every, r.run);
    }
    else if (step.operation == Operation::CopyToPoints)
    {
        auto& c = step.copies;
        words.all(c.source, c.slot, c.count, c.moving, c.align, c.animated, c.seed, c.scale, c.rotationFrom, c.rotationTo, c.copyColumn, c.centerColumn);
    }
    else if (step.operation == Operation::Sweep)
    {
        auto& s = step.sweep;
        words.all(s.path, s.section, s.segments, s.sides, s.capped, s.tile, s.animated, s.slot, s.closed, s.moving, s.length, s.pathRadius, s.turns,
            s.sweepDegrees, s.tileLength, s.values, s.radiusCurve, s.twistCurve);
    }
    else if (step.operation == Operation::PointSet)
    {
        auto& m = step.mesh;
        words.all(m.slot, m.points, m.triangles, m.columns, m.edges, m.boundary, m.places, m.fill, m.everyInnerLine, m.flip, m.precision, m.distance);
    }
    return !words.ok ? Problem::Packet : validParameters(step) ? Problem::None : Problem::Parameters;
}

Result readPacket(const std::uint8_t* bytes, std::size_t size, std::vector<Step>& steps, Counts& counts,
    Failure* failure) noexcept
{
    const auto fail = [&](Problem problem, std::uint32_t step)
    {
        if (failure != nullptr)
        {
            *failure = {problem, step};
        }
        return Result::InvalidArgument;
    };
    if (bytes == nullptr || size > kLbMaxGeometryPacketBytes)
    {
        return fail(Problem::Packet, 0);
    }
    auto words = Words{bytes, size};
    std::uint32_t header[4]{}; // magic, version, steps, bytes of the packet
    words.read(header);
    if (!words.ok || header[0] != kLbGeometryPacketMagic || header[1] != kLbGeometryPacketVersion || header[3] != size)
    {
        return fail(Problem::Packet, 0);
    }
    if (header[2] == 0 || header[2] > kLbMaxGeometrySteps)
    {
        return fail(Problem::Order, 0);
    }
    // Everything is read and checked once with no memory taken, then read again into the list.
    auto again = words;
    auto step = Step{};
    for (auto i = 0u; i < header[2]; ++i)
    {
        const auto problem = readStep(words, i, step);
        if (problem != Problem::None)
        {
            return fail(problem, i);
        }
    }
    if (words.left != 0)
    {
        return fail(Problem::Packet, header[2] - 1);
    }
    try
    {
        auto read = std::vector<Step>(header[2]);
        for (auto i = 0u; i < header[2]; ++i)
        {
            readStep(again, i, read[i]);
        }
        const auto status = predict(read.data(), header[2], {}, counts, failure);
        if (status == Result::Ok)
        {
            steps = std::move(read);
        }
        return status;
    }
    catch (const std::bad_alloc&)
    {
        fail(Problem::Limit, 0);
        return Result::InsufficientWork;
    }
}

}
