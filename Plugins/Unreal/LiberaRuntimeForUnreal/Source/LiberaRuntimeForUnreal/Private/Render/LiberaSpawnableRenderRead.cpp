// What the draws of an instance read from the effect's host (FLiberaHostAccess): the same for sprites, models, decals, metaballs and GPU systems.
#include "LiberaSpawnableRenderStateImpl.h"

bool FLiberaSpawnableRenderState::FImpl::ReadDrawRows(const FInstance& instance, const TArray<FGuid>& rows, FMatrix& matrix) const
{
    const auto host = Host(instance);
    for (auto row = 0; row < 4; ++row)
    {
        auto value = FVector4{};
        auto width = int32{};
        if (!rows.IsValidIndex(row) || host.ReadValue(rows[row], value, width) != ELiberaRuntimeResult::Ok || width != 4 || !Finite(value)) return false;
        for (auto column = 0; column < 4; ++column) matrix.M[column][row] = value[column];
    }
    return true;
}

bool FLiberaSpawnableRenderState::FImpl::ReadParticles(const FInstance& instance, const FGuid& system, int32 count,
    liberafx::RenderParticle* particles, double* custom, int32 customStride) const
{
    if (count <= 0) return true;
    const auto host = Host(instance);
    auto written = std::size_t{};
    return host && host->cpuParticleReadRender(host.Scope, FLiberaNodeBytes(system), 0, particles, static_cast<std::size_t>(count), written,
        customStride ? custom : nullptr, static_cast<std::size_t>(customStride)) == liberafx::Result::Ok && written == static_cast<std::size_t>(count);
}

bool FLiberaSpawnableRenderState::FImpl::IsGpuSystemStopped(const FInstance& instance, const FGuid& node) const
{
    const auto host = Host(instance);
    return host && host->gpuSystemStopped(host.Container(), FLiberaNodeBytes(node));
}

void FLiberaSpawnableRenderState::FImpl::ReadAnchor(FInstance& instance) const
{
    double place[3]{};
    const auto host = Host(instance);
    const auto read = host && host.Container() && host->instancePosition(host.Container(), host.Scope.instanceId, place) == liberafx::Result::Ok;
    instance.Anchor->Position = read ? FVector(place[0], place[1], place[2]) : FVector::ZeroVector;
}
