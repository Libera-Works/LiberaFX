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

bool FLiberaSpawnableRenderState::FImpl::ReadWorldFields(const FInstance& instance, int32 step, TConstArrayView<uint32>& words) const
{
    words = {};
    const auto host = Host(instance);
    if (!host) return false;
    const std::uint32_t* data = nullptr;
    auto size = std::size_t{};
    const auto result = host->worldFieldGpuData(host.Scope, step, data, size);
    if (result == liberafx::Result::InvalidHandle) return true; // the scope has no CPU world: nothing to upload
    if (result != liberafx::Result::Ok || size > static_cast<std::size_t>(MAX_int32)) return false;
    words = TConstArrayView<uint32>(reinterpret_cast<const uint32*>(data), static_cast<int32>(size));
    return true;
}

double FLiberaSpawnableRenderState::FImpl::TakenGpuBirths(bool burst, const FInstance& instance, const FGuid& node, double value) const
{
    const auto host = Host(instance);
    return host ? host->gpuBirths(burst, host.Container(), FLiberaNodeBytes(node), value) : 0.0;
}

bool FLiberaSpawnableRenderState::FImpl::IsGpuSystemStopped(const FInstance& instance, const FGuid& node) const
{
    const auto host = Host(instance);
    return host && host->gpuSystemStopped(host.Container(), FLiberaNodeBytes(node));
}

bool FLiberaSpawnableRenderState::FImpl::PlaceFieldSource(liberafx::FieldSourceKind kind, uint32 source, const FInstance& instance) const
{
    const auto host = Host(instance);
    return host && host->setFieldSourceScope(kind, source, host.Scope) == liberafx::Result::Ok;
}

void FLiberaSpawnableRenderState::FImpl::ReadAnchor(FInstance& instance) const
{
    double place[3]{};
    const auto host = Host(instance);
    const auto read = host && host.Container() && host->instancePosition(host.Container(), host.Scope.instanceId, place) == liberafx::Result::Ok;
    instance.Anchor->Position = read ? FVector(place[0], place[1], place[2]) : FVector::ZeroVector;
}
