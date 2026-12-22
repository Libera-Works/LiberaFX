#include "LbCpuParticlesInternal.h"
#include "liberafx/engine/Fields/LbParticleField.h"

// Particle Field (#120, docs/design/field-kinds.md §10.6): a CPU system that feeds a Particle Field carries the Field's
// internal tag. With its captured points it hands each such Field the values it gathers, 3 a point in the same order
// as the points: the velocity in effect world (through the Draw Matrix), or a custom attribute's lanes (missing lanes 0).
namespace liberafx::cpu_particle_detail {

void captureGatherValues(const System& system, const std::vector<world_field::Definition>& fields, world_field::Frame& frame)
{
    for (std::size_t row = 0; row < fields.size(); ++row)
    {
        const auto& field = fields[row];
        if (field.kind != world_field::Kind::Gather || field.gatherSource != world_field::GatherSource::Cpu ||
            field.gatherChannel == static_cast<std::uint8_t>(particle_field::Channel::Density) || field.queryTags.size() != 1 ||
            std::find(system.tables->tags.begin(), system.tables->tags.end(), field.queryTags[0]) == system.tables->tags.end())
            continue;
        const auto velocity = field.gatherChannel == static_cast<std::uint8_t>(particle_field::Channel::Velocity);
        auto values = std::vector<double>{};
        const auto& data = system.particleData;
        const auto slots = std::min<std::size_t>(system.capacity, data.slots);
        for (auto slot = std::size_t{}; slot < slots; ++slot)
        {
            // The same particles, in the same order, as captureWorldFields' points.
            if (!data.active[slot] || !std::isfinite(data.position[0][slot]) || !std::isfinite(data.position[1][slot]) ||
                !std::isfinite(data.position[2][slot]))
                continue;
            double out[3]{};
            if (velocity)
            {
                const double local[3] = {data.velocity[0][slot], data.velocity[1][slot], data.velocity[2][slot]};
                world_field::transformVector(system.drawMatrix(), local, out);
            }
            else
                for (auto lane = 0u; lane < 3 && lane < field.gatherWidth; ++lane)
                {
                    const auto channel = static_cast<std::size_t>(field.gatherAttribute) + lane;
                    if (channel < data.custom.size()) out[lane] = data.custom[channel][slot];
                }
            values.insert(values.end(), out, out + 3);
        }
        frame.addGatherValues(static_cast<std::uint32_t>(row), std::move(values));
    }
}
} // namespace liberafx::cpu_particle_detail
