#pragma once
#include "liberafx/engine/Procedural/LbGeometryPlan.h"
#include "liberafx/engine/Procedural/LbPixelProgram.h"
#include "liberafx/engine/Procedural/LbVertexRules.h"
#include "liberafx/engine/PointSets/LbPointSet.h"
#include "liberafx/LiberaFX.h"
#include "liberafx/engine/Renderer/LbRibbonAdapter.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace liberafx::procedural_adapter {

using Input = ribbon_adapter::Input;
using Read = ribbon_adapter::Read;
// Where a connected input of a model writes its four numbers: step = a Modifier step and block = 0..3 of its sixteen values,
// or a Sweep step and block = 0, its only one. After the last step come the values from outside of the model's rules: value k is
// block k % 4 of step steps.size() + k / 4.
struct ModelTarget
{
    std::uint32_t step = 0, block = 0;
};
// Where a connected input of a texture or material writes: a constant row of the program, and for each lane of the row the
// component of the input that goes there, or -1 to leave the lane.
struct PixelTarget
{
    std::uint32_t row = 0;
    std::array<std::int32_t, 4> lanes{-1, -1, -1, -1};
};
// How a material goes onto what is behind it (header[4] of a PFX1 block). Only the material decides it (#342).
// Opaque and Masked (#343) write depth and are drawn with the opaque scene. Opaque ignores opacity; Masked draws a pixel
// where its opacity is the cutoff (header[7], 0..1) or more, and nothing where it is less.
enum class Blend : std::uint32_t { Alpha = 0, Additive = 1, Opaque = 2, Masked = 3 };
constexpr auto writesDepth(Blend blend) -> bool { return blend >= Blend::Opaque; }
// A Point Set whose points a model copies its geometry to, whose curve it sweeps along, or whose triangles it starts from: its index in the table of the scope, and its name for messages.
struct PointSetInput
{
    std::uint32_t index = 0;
    std::string name;
};
// A Point Set of the scope as it is now; the copy shares its data. False while it has no points: the game or the engine has
// not given them yet.
using ReadPoints = std::function<bool(std::uint32_t index, point_set::PointSet& set)>;
struct Definition
{
    std::uint32_t kind = 0, resolution = 256;
    Blend blend = Blend::Alpha;
    float cutoff = 0; // Masked
    bool doubleSided = true;
    bool receivesFog = true; // #647: of the scene
    float emission = 1;
    std::uint32_t textureMask = 0;
    // A model: its steps, and only the inputs that are connected, each with its target.
    std::vector<geometry_plan::Step> steps;
    geometry_plan::Counts counts;
    std::vector<ModelTarget> targets;
    // The values that differ from vertex to vertex (LbVertexRules.h), as the package has them, and the values from outside they read.
    std::vector<std::uint8_t> vertexRules;
    std::uint32_t outerValues = 0;
    // A model that reads Point Sets: the sets by CopyRule::slot and SweepRule::slot, the name of the model for messages, and the
    // most memory it may keep (0: only the limit of a model), as its size is known only when the points are there.
    std::vector<PointSetInput> pointSets;
    std::string name;
    std::uint64_t maximumBytes = 0;
    bool isPointSet = false; // the model is a Point Set of that name (#192, table kind 15) and is not drawn itself
    // A texture or material: the program (LbPixelProgram.h), four floats a row, and only the inputs that are connected, each with
    // its target.
    LiberaProceduralPixelProgram pixel{};
    std::vector<float> rows;
    std::vector<PixelTarget> pixelTargets;
    std::vector<Input> inputs;
};
// Why a device cannot make a Procedural Texture of this size, or empty when it can. An adapter asks before it creates the texture and
// shows the text; it never makes a smaller one instead.
[[nodiscard]] inline auto textureSizeProblem(std::uint32_t resolution, std::uint64_t deviceMaximum) -> std::string
{
    if (resolution <= deviceMaximum) return {};
    return "A Procedural Texture has " + std::to_string(resolution) + " x " + std::to_string(resolution) +
        " pixels, but this device can create at most " + std::to_string(deviceMaximum) + " x " + std::to_string(deviceMaximum) +
        ". Choose a smaller resolution on the texture.";
}
// Why the graphics memory cannot hold a Procedural Texture of this size, or empty when it can. available is what the graphics API gives
// this program in bytes, and 0 when the engine does not report it: then nothing is refused here.
[[nodiscard]] inline auto textureMemoryProblem(std::uint32_t resolution, std::uint64_t available) -> std::string
{
    constexpr auto mebibyte = std::uint64_t{1024} * 1024;
    const auto needed = std::uint64_t{resolution} * resolution * 8; // RGBA16F, one level
    if (available == 0 || needed <= available) return {};
    return "A Procedural Texture of " + std::to_string(resolution) + " x " + std::to_string(resolution) + " pixels needs " +
        std::to_string((needed + mebibyte - 1) / mebibyte) + " MiB of graphics memory, but only " + std::to_string(available / mebibyte) +
        " MiB are available to this program. Choose a smaller resolution on the texture.";
}
inline auto rowCount(const Definition& definition) -> std::uint32_t { return static_cast<std::uint32_t>(definition.rows.size() / 4); }
// #341: the particle values that a material reads, as libera_procedural_pixel_particle_rows counts them.
inline auto particleRows(const Definition& definition) -> std::uint32_t
{
    return libera_procedural_pixel_particle_rows(&definition.pixel, definition.rows.data(), rowCount(definition));
}
// #285: the material reads the LOD transition of its draw.
inline auto readsLodFade(const Definition& definition) -> bool
{
    return libera_procedural_pixel_has_operation(&definition.pixel, definition.rows.data(), rowCount(definition),
        static_cast<std::uint32_t>(procedural::PixelOperation::Particle), 2) != 0;
}
// #501: the material reads how the surface looks (Fresnel, Surface Normal), so its mesh needs normals.
inline auto readsNormal(const Definition& definition) -> bool
{
    const auto has = [&](procedural::PixelOperation operation) {
        return libera_procedural_pixel_has_operation(&definition.pixel, definition.rows.data(), rowCount(definition),
            static_cast<std::uint32_t>(operation), 0xffffffffu) != 0;
    };
    return has(procedural::PixelOperation::Fresnel) || has(procedural::PixelOperation::SurfaceNormal);
}
// #391: the material fades where it meets the scene, so it needs the scene's depth.
inline auto readsDepthFade(const Definition& definition) -> bool
{
    return libera_procedural_pixel_has_operation(&definition.pixel, definition.rows.data(), rowCount(definition),
        static_cast<std::uint32_t>(procedural::PixelOperation::DepthFade), 0xffffffffu) != 0;
}
// The last particle channel (LbParticleMaterial.h: 0-3 standard, 4-7 colour, 8 on the attributes) that a Particle Param of
// the material reads, plus 1. 0: none.
inline auto linkedChannels(const Definition& definition) -> std::uint32_t
{
    auto channels = 0u;
    for (auto n = std::size_t{}; n < definition.pixel.stepCount; ++n)
    {
        const auto* step = definition.rows.data() + n * 8;
        if (step[0] != static_cast<float>(procedural::PixelOperation::ParticleParam)) continue;
        const auto* how = definition.rows.data() + (std::size_t{definition.pixel.stepCount} * 2 + static_cast<std::size_t>(step[6])) * 4;
        if (how[3] != 1) continue; // not linked
        for (auto lane = 0; lane < std::clamp(static_cast<int>(how[2]), 1, 4); ++lane)
            channels = std::max(channels, static_cast<std::uint32_t>(how[4 + lane]) + 1);
    }
    return channels;
}

// A material's blend as one number for its pixel shader (Core/Shared/Shaders/Procedural/Surface.lsl): -2 Alpha or
// Additive, -1 Opaque, else a masked material's cutoff.
inline auto surfaceValue(const Definition& definition) -> float
{
    return definition.blend == Blend::Masked ? definition.cutoff : definition.blend == Blend::Opaque ? -1.0f : -2.0f;
}

// What is wrong with the Point Sets of a model that was read, or null: each step names a listed one and leaves open what only
// the set knows, and each listed one has a step.
inline auto pointSetProblem(const Definition& definition) -> const char*
{
    auto used = 0u;
    const auto listed = definition.pointSets.size();
    for (const auto& step : definition.steps)
    {
        if (step.operation == geometry_plan::Operation::Sweep && step.sweep.path == geometry_plan::SweepPath::Given)
        {
            if (step.sweep.slot >= listed || step.sweep.closed != 0)
            {
                return "a Sweep reads a Point Set that the model does not list";
            }
            used |= 1u << step.sweep.slot;
        }
        else if (step.operation == geometry_plan::Operation::PointSet)
        {
            const auto slots = step.mesh.fill != 0 ? step.mesh.fill : 1u << step.mesh.slot;
            if (slots >> listed != 0 || step.mesh.points != 0)
            {
                return "a step starts from a Point Set that the model does not list";
            }
            used |= slots;
        }
        else if (step.operation == geometry_plan::Operation::CopyToPoints && step.copies.source == geometry_plan::PointSource::Given)
        {
            if (step.copies.slot >= listed || step.copies.count != 0 || step.copies.moving != 0)
            {
                return "a step copies to points that the model does not list";
            }
            used |= 1u << step.copies.slot;
        }
    }
    return used + 1 == 1u << listed ? nullptr : "no step reads one of them";
}

// A model is an LFGP packet (LbGeometryPlan.h), a texture or material a PFX1 block. Both are bounded and endian-explicit,
// not memory dumps of engine objects.
// LIBERA_UNSUPPORTED_BINARY: a model as PFX1, which older converters wrote. Its effect has to be exported again.
inline auto decode(const std::uint8_t* bytes, std::size_t count, Definition& output) -> LiberaResult
{
    const auto endian = std::uint32_t{1};
    if (!bytes || count < 48 || *reinterpret_cast<const std::uint8_t*>(&endian) != 1)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    std::uint32_t header[1]{};
    std::memcpy(header, bytes, sizeof(header));
    if (header[0] == geometry_plan::kLbGeometryPacketMagic)
    {
        auto model = Definition{};
        auto plan = std::uint32_t{}; // the bytes of the steps; the rules follow them
        std::memcpy(&plan, bytes + 12, sizeof(plan));
        plan = static_cast<std::uint32_t>(std::min<std::size_t>(plan, count));
        auto result = geometry_plan::readPacket(bytes, plan, model.steps, model.counts);
        if (result == Result::Ok && plan != count)
        {
            auto rules = vertex_rules::Rules{};
            result = vertex_rules::Rules::read(bytes + plan, count - plan, model.steps, rules);
            result = result != Result::Ok ? result :
                geometry_plan::predict(model.steps.data(), static_cast<std::uint32_t>(model.steps.size()), {}, model.counts);
            model.vertexRules.assign(bytes + plan, bytes + count);
            model.outerValues = rules.outerValues();
        }
        if (result == Result::Ok)
        {
            output = std::move(model);
        }
        return static_cast<LiberaResult>(result);
    }
    auto candidate = Definition{};
    auto& pixel = candidate.pixel;
    std::memcpy(&pixel, bytes, sizeof(pixel));
    if (pixel.magic == procedural::kPixelProgramMagic && pixel.version == procedural::kPixelProgramVersion && pixel.kind == 0)
    {
        return LIBERA_UNSUPPORTED_BINARY;
    }
    const auto size = count - sizeof(pixel);
    if (count > procedural::kPixelMaximumPacketBytes || size % 16 != 0)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    candidate.rows.resize(size / 4);
    if (size != 0)
    {
        std::memcpy(candidate.rows.data(), bytes + sizeof(pixel), size);
    }
    const auto result = libera_procedural_pixel_validate(&pixel, candidate.rows.data(), rowCount(candidate), nullptr);
    if (result != LIBERA_OK)
    {
        return result;
    }
    candidate.kind = pixel.kind; candidate.resolution = pixel.resolution; candidate.blend = static_cast<Blend>(pixel.blend);
    candidate.cutoff = pixel.cutoff; candidate.doubleSided = (pixel.flags & LIBERA_PROCEDURAL_DOUBLE_SIDED) != 0;
    candidate.receivesFog = (pixel.flags & LIBERA_PROCEDURAL_IGNORES_FOG) == 0; candidate.emission = pixel.emission;
    output = std::move(candidate);
    return LIBERA_OK;
}

inline auto read(const Input& input, const Read& source, float* output) -> LiberaResult
{
    if (input.width == 0 || input.width > 4 || input.component + input.width > 4)
    {
        return LIBERA_INVALID_ARGUMENT;
    }
    auto values = input.defaults;
    auto width = static_cast<std::uint8_t>(input.width);
    if (input.connected)
    {
        if (!source)
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        const auto result = source(input.source, values.data(), width);
        if (result != LIBERA_OK || width < input.component + input.width)
        {
            return result == LIBERA_OK ? LIBERA_INVALID_ARGUMENT : result;
        }
    }
    for (auto i = 0u; i < input.width; ++i)
    {
        const auto value = values[input.connected ? input.component + i : i];
        if (!std::isfinite(value) || std::abs(value) > 1000000)
        {
            return LIBERA_NON_FINITE;
        }
        output[i] = static_cast<float>(value);
    }
    return LIBERA_OK;
}

class Resource final
{
public:
    explicit Resource(const Definition& definition) : definition_(definition) {}
    Resource(const Resource&) = delete;
    auto operator=(const Resource&) -> Resource& = delete;
    auto initialize() -> LiberaResult
    {
        if (definition_.kind == 0)
        {
            return initializeModel();
        }
        if (definition_.inputs.size() != definition_.pixelTargets.size())
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        for (const auto& target : definition_.pixelTargets)
        {
            if (libera_procedural_pixel_row_can_change(&definition_.pixel, definition_.rows.data(), rowCount(definition_), target.row) == 0)
            {
                return LIBERA_INVALID_ARGUMENT;
            }
        }
        const auto result = libera_procedural_pixel_validate(&definition_.pixel, definition_.rows.data(), rowCount(definition_), &usesTime_);
        return result == LIBERA_OK && !validTextureSlots() ? LIBERA_INVALID_ARGUMENT : result;
    }
    // The rows of a pixel program remain borrowed until next update; engine GPU adapters
    // copy changed contents into retained upload storage before submitting RT work.
    // A model that reads Point Sets is built at the first update where `points` has them all, and reads them only then, except
    // the curve of a Sweep that moves: that one is read at every update, and the last one stays while there is none.
    // Until then, and when it cannot be built with them, it is empty and the update succeeds: see takeMessage.
    auto update(const Read& source, double time, bool& dirty, const ReadPoints& points = {}) -> LiberaResult
    {
        if (!std::isfinite(time) || std::abs(time) > 1e9)
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        auto valuesChanged = false;
        for (auto i = std::size_t{}; i < definition_.inputs.size(); ++i)
        {
            auto values = std::array<float, 4>{};
            const auto result = read(definition_.inputs[i], source, values.data());
            if (result != LIBERA_OK)
            {
                return result;
            }
            if (definition_.kind != 0)
            {
                valuesChanged = writeRow(definition_.pixelTargets[i], values) || valuesChanged;
                continue;
            }
            auto* target = inputValues(i);
            if (std::memcmp(target, values.data(), sizeof(values)) != 0)
            {
                std::memcpy(target, values.data(), sizeof(values));
                valuesChanged = true;
            }
        }
        if (definition_.kind == 0)
        {
            if (state_ != State::Built && !buildWithPoints(points, time))
            {
                dirty = false;
                return LIBERA_OK;
            }
            followCurves(points);
            if (!rules_.empty() && (valuesChanged || !rulesRan_))
            {
                const auto ran = rules_.run(model_, outer_.data());
                if (ran != Result::Ok)
                {
                    return static_cast<LiberaResult>(ran);
                }
                rulesRan_ = true;
            }
            auto changed = std::uint32_t{};
            const auto result = model_.evaluate(definition_.steps.empty() ? nullptr : definition_.steps.data(),
                static_cast<std::uint32_t>(definition_.steps.size()), time, changed, nullptr,
                curves_.empty() ? nullptr : curves_.data(), static_cast<std::uint32_t>(curves_.size()));
            dirty = changed != 0 || first_;
            if (result == Result::Ok)
            {
                first_ = false;
            }
            return static_cast<LiberaResult>(result);
        }
        if (valuesChanged || !pixelValid_)
        {
            // The shader limits what a wire brings, so only a texture slot without a texture is an error.
            usesTime_ = libera_procedural_pixel_uses_time(&definition_.pixel, definition_.rows.data(), rowCount(definition_));
            pixelValid_ = validTextureSlots();
            if (!pixelValid_)
            {
                return LIBERA_INVALID_ARGUMENT;
            }
        }
        dirty = first_ || valuesChanged || (usesTime_ != 0 && time != previousTime_);
        first_ = false; previousTime_ = time;
        return LIBERA_OK;
    }
    // A model without its points yet has no vertices: draw nothing, and size the buffers when an update says dirty.
    auto view(LiberaProceduralModelView& output) const -> LiberaResult
    {
        output = model_.view();
        if (state_ != State::Built)
        {
            return LIBERA_OK;
        }
        return output.vertices != nullptr ? LIBERA_OK : LIBERA_INVALID_HANDLE;
    }
    // For the attributes of the vertices of view().
    auto model() const -> const geometry_plan::Instance& { return model_; }
    // The program's rows with the values of the last update, four floats each.
    auto rows() const -> const std::vector<float>& { return definition_.rows; }
    // Without the steps of a model that has no inputs: its plan holds them.
    auto definition() const -> const Definition& { return definition_; }
    // Why a model is not drawn, for the log of the engine: once, and empty afterwards.
    auto takeMessage() -> std::string
    {
        return std::exchange(message_, {});
    }
    // A model that cannot be built with the points it was given, and why: takeMessage has the text.
    auto refused() const -> bool { return state_ == State::Refused; }
    // A pixel program that reads the local time (known from initialize on).
    auto usesTime() const -> bool { return usesTime_ != 0; }
private:
    enum class State { Built, Waiting, Refused };

    auto initializeModel() -> LiberaResult
    {
        if (definition_.inputs.size() != definition_.targets.size())
        {
            return LIBERA_INVALID_ARGUMENT;
        }
        for (const auto& target : definition_.targets)
        {
            if (target.block > 3 || (target.step >= definition_.steps.size() &&
                    (target.step - definition_.steps.size()) * 4 + target.block >= definition_.outerValues))
            {
                return LIBERA_INVALID_ARGUMENT;
            }
        }
        if (!definition_.vertexRules.empty())
        {
            const auto result = vertex_rules::Rules::read(definition_.vertexRules.data(), definition_.vertexRules.size(), definition_.steps, rules_);
            if (result != Result::Ok)
            {
                return static_cast<LiberaResult>(result);
            }
            outer_.resize(definition_.outerValues * std::size_t{4});
            definition_.vertexRules = {};
        }
        if (!definition_.pointSets.empty())
        {
            state_ = State::Waiting;
            return LIBERA_OK;
        }
        return static_cast<LiberaResult>(buildModel({}));
    }
    auto buildModel(const std::vector<geometry_plan::Points>& points) -> Result
    {
        auto plan = geometry_plan::Plan{};
        auto result = geometry_plan::Plan::create(definition_.steps.data(), static_cast<std::uint32_t>(definition_.steps.size()),
            {}, plan, nullptr, points.data(), static_cast<std::uint32_t>(points.size()));
        if (result == Result::Ok)
        {
            result = geometry_plan::Instance::create(plan, model_);
        }
        if (result == Result::Ok && definition_.inputs.empty())
        {
            definition_.steps = {};
        }
        return result;
    }
    auto buildWithPoints(const ReadPoints& read, double time) -> bool
    {
        if (state_ == State::Refused)
        {
            return false;
        }
        const auto sets = definition_.pointSets.size();
        auto positions = std::vector<std::vector<float>>(sets), normals = std::vector<std::vector<float>>(sets);
        auto points = std::vector<geometry_plan::Points>(sets);
        auto given = std::vector<point_set::PointSet>(sets);
        for (auto slot = std::size_t{}; slot < sets; ++slot)
        {
            const auto& set = definition_.pointSets[slot];
            const auto mesh = reads(slot, geometry_plan::Operation::PointSet);
            const auto places = !mesh || reads(slot, geometry_plan::Operation::CopyToPoints) || reads(slot, geometry_plan::Operation::Sweep);
            if (!read || !read(set.index, given[slot]) || given[slot].count(point_set::Domain::Point) == 0 ||
                (places && (point_set::places(given[slot], positions[slot], normals[slot]) != Result::Ok || positions[slot].empty())))
            {
                // Not at the first update: the sets of the scope may be made in the same frame.
                if (waitingSince_ && time > *waitingSince_ && !told_)
                {
                    message_ = about("draws nothing until the Point Set '" + set.name + "' has points.");
                    told_ = true;
                }
                waitingSince_ = waitingSince_.value_or(time);
                return false;
            }
            points[slot] = {positions[slot].data(), normals[slot].data(), static_cast<std::uint32_t>(positions[slot].size() / 3),
                given[slot].curve() ? &given[slot] : nullptr, mesh ? &given[slot] : nullptr};
        }
        auto moving = std::uint32_t{};
        auto surfaces = std::vector<std::shared_ptr<const point_set::PointSet>>{}; // held until the model has them
        for (auto& step : definition_.steps)
        {
            if (step.operation == geometry_plan::Operation::CopyToPoints && step.copies.source == geometry_plan::PointSource::Given)
            {
                step.copies.count = points[step.copies.slot].count;
            }
            else if (step.operation == geometry_plan::Operation::Sweep && step.sweep.path == geometry_plan::SweepPath::Given)
            {
                geometry_plan::describeCurves(given[step.sweep.slot], step.sweep); // not a curve: buildModel says so
                moving |= step.sweep.moving << step.sweep.slot;
            }
            else if (step.operation == geometry_plan::Operation::PointSet)
            {
                const auto slot = step.mesh.slot;
                if (step.mesh.fill != 0)
                {
                    auto notes = geometry_plan::FillNotes{};
                    auto& surface = surfaces.emplace_back();
                    auto lines = std::vector<const point_set::PointSet*>{};
                    for (auto set = std::size_t{}; set < sets; ++set)
                    {
                        if ((step.mesh.fill >> set & 1u) != 0)
                        {
                            lines.push_back(&given[set]);
                        }
                    }
                    if (geometry_plan::fillCurves(lines.data(), static_cast<std::uint32_t>(lines.size()), step.mesh, surface, notes) != Result::Ok)
                    {
                        message_ = about(refusal() + fillProblem(notes.problem, step.mesh.fill, given));
                        state_ = State::Refused;
                        return false;
                    }
                    geometry_plan::describeMesh(*surface, step.mesh); // too much memory: predict refuses the counts that are missing
                }
                else if (geometry_plan::describeMesh(given[slot], step.mesh) == Result::InvalidArgument)
                {
                    message_ = about(refusal() + "the Point Set '" + definition_.pointSets[slot].name + (given[slot].animated() ?
                        "' is moved by a skeleton or by morphs. Draw the engine's model instead; an emitter can follow it." :
                        "' has points but no triangles, and a model needs them."));
                    state_ = State::Refused;
                    return false;
                }
            }
        }
        auto counts = geometry_plan::Counts{};
        auto result = geometry_plan::predict(definition_.steps.data(), static_cast<std::uint32_t>(definition_.steps.size()), {}, counts);
        if (result == Result::Ok && definition_.maximumBytes != 0 && counts.retainedBytes > definition_.maximumBytes)
        {
            result = Result::InsufficientWork;
        }
        if (result == Result::Ok)
        {
            result = buildModel(points);
        }
        state_ = result == Result::Ok ? State::Built : State::Refused;
        if (state_ == State::Built && moving != 0)
        {
            movingSlots_ = moving;
            held_ = std::move(given);
            curves_.resize(sets);
            for (auto slot = std::size_t{}; slot < sets; ++slot)
            {
                curves_[slot].curve = held_[slot].curve() ? &held_[slot] : nullptr;
            }
        }
        if (state_ == State::Refused)
        {
            auto names = std::string{};
            for (auto slot = std::size_t{}; slot < sets; ++slot)
            {
                names += (slot == 0 ? "" : ", ") + std::to_string(given[slot].count(point_set::Domain::Point)) + " points of the Point Set '" +
                    definition_.pointSets[slot].name + "'";
            }
            message_ = about(refusal() + "with " + names + (result == Result::InsufficientWork ?
                " it has too many vertices or triangles, or takes too much memory." : " a point is too far away or not a number, or the Point Set of a Sweep is not a spline."));
        }
        return state_ == State::Built;
    }
    auto fillProblem(geometry_plan::FillProblem problem, std::uint32_t slots, const std::vector<point_set::PointSet>& given) const -> std::string
    {
        auto names = std::string{};
        for (auto slot = std::size_t{}; slot < given.size(); ++slot)
        {
            const auto name = "'" + definition_.pointSets[slot].name + "'";
            if ((slots >> slot & 1u) != 0 && problem == geometry_plan::FillProblem::NotCurves && !given[slot].curve())
            {
                return "the Point Set " + name + " has no lines to fill: it is not a spline.";
            }
            names += (slots >> slot & 1u) == 0 ? "" : (names.empty() ? "" : ", ") + name;
        }
        const auto lines = (slots & (slots - 1)) == 0 ? "the lines of the Point Set " + names : "the lines of the Point Sets " + names;
        switch (problem)
        {
        case geometry_plan::FillProblem::NoSurface: return lines + " enclose no surface.";
        case geometry_plan::FillProblem::NotFinite: return lines + " have a point that is too far away or not a number.";
        default: return lines + " are too many to fill, or cross in too many places. A larger Precision or Distance makes fewer points.";
        }
    }
    auto reads(std::size_t slot, geometry_plan::Operation operation) const -> bool
    {
        return std::any_of(definition_.steps.begin(), definition_.steps.end(), [=](const geometry_plan::Step& step)
        {
            if (operation == geometry_plan::Operation::PointSet && step.mesh.fill != 0)
            {
                return step.operation == operation && (step.mesh.fill >> slot & 1u) != 0;
            }
            return step.operation == operation && slot == (operation == geometry_plan::Operation::PointSet ? step.mesh.slot :
                operation == geometry_plan::Operation::Sweep ? step.sweep.slot : step.copies.slot);
        });
    }
    // The curves of now. The data is shared, so this takes no memory.
    void followCurves(const ReadPoints& read)
    {
        for (auto slot = std::size_t{}; slot < curves_.size(); ++slot)
        {
            if ((movingSlots_ >> slot & 1u) != 0 && read && read(definition_.pointSets[slot].index, next_) && next_.curve())
            {
                std::swap(held_[slot], next_);
            }
        }
    }
    auto about(const std::string& text) const -> std::string
    {
        return (definition_.isPointSet ? "The Point Set '" : "The Procedural Model '") + definition_.name + "' " + text;
    }
    auto refusal() const -> std::string { return definition_.isPointSet ? "is empty: its Procedural Model cannot be built: " : "is not drawn: "; }
    auto inputValues(std::size_t index) -> float*
    {
        const auto& target = definition_.targets[index];
        if (target.step >= definition_.steps.size())
        {
            return outer_.data() + ((target.step - definition_.steps.size()) * 4 + target.block) * 4;
        }
        auto& step = definition_.steps[target.step];
        return step.operation == geometry_plan::Operation::Sweep ? step.sweep.values : step.modifier.values + target.block * 4;
    }
    // The lanes of a constant row that an input gives. True when one of them has a new value.
    auto writeRow(const PixelTarget& target, const std::array<float, 4>& values) -> bool
    {
        auto* row = definition_.rows.data() + (definition_.pixel.stepCount * procedural::kPixelStepRows + target.row) * std::size_t{4};
        auto changed = false;
        for (auto lane = std::size_t{}; lane < 4; ++lane)
        {
            if (target.lanes[lane] < 0) continue;
            const auto value = values[static_cast<std::size_t>(target.lanes[lane])];
            changed = changed || std::memcmp(row + lane, &value, sizeof(value)) != 0;
            row[lane] = value;
        }
        return changed;
    }
    auto validTextureSlots() const -> bool
    {
        const auto* rows = definition_.rows.data();
        for (auto step = std::size_t{}; step < definition_.pixel.stepCount; ++step)
        {
            const auto* first = rows + step * 8;
            if (first[0] != static_cast<float>(procedural::PixelOperation::TextureSample) &&
                first[0] != static_cast<float>(procedural::PixelOperation::SpriteFlipbook)) continue;
            const auto row = definition_.pixel.stepCount * procedural::kPixelStepRows + static_cast<std::size_t>(-1 - first[3]);
            const auto slot = rows[row * 4];
            if (!(slot >= 0 && slot < static_cast<float>(LIBERA_PIXEL_MAX_TEXTURES)) || (definition_.textureMask & (1u << static_cast<std::uint32_t>(slot))) == 0) return false;
        }
        return true;
    }
    Definition definition_;
    geometry_plan::Instance model_;
    vertex_rules::Rules rules_;
    std::vector<float> outer_;
    bool rulesRan_ = false;
    State state_ = State::Built; // a model of Point Sets starts as Waiting
    // Point Sets with a curve that moves: a bit for each slot, the sets as last read, and what the plan takes of them.
    std::uint32_t movingSlots_ = 0;
    std::vector<point_set::PointSet> held_;
    point_set::PointSet next_;
    std::vector<geometry_plan::Points> curves_;
    std::optional<double> waitingSince_;
    bool told_ = false;
    std::string message_;
    std::uint32_t usesTime_ = 0;
    bool first_ = true;
    bool pixelValid_ = true;
    double previousTime_ = 0;
};
}
