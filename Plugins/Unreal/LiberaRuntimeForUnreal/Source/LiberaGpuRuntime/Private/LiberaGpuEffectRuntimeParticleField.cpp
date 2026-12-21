// Particle Field (#120, docs/design/field-kinds.md §10.6): the Fields a GPU particle program feeds.
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuState.h"

int32 ULiberaGpuEffectRuntime::GetParticleFieldCount() const
{
    return State ? State->ParticleFields.Num() : 0;
}

const FLiberaGpuParticleFieldGather* ULiberaGpuEffectRuntime::GetParticleField(int32 index) const
{
    return State && State->ParticleFields.IsValidIndex(index) ? &State->ParticleFields[index]->Gather : nullptr;
}

void ULiberaGpuEffectRuntime::SetParticleFieldGather(int32 index, bool enabled, const float gridRows[12])
{
    check(IsInGameThread());
    if (State && State->ParticleFields.IsValidIndex(index)) State->ParticleFields[index]->Configure(enabled, gridRows);
}

bool ULiberaGpuEffectRuntime::ConsumeParticleField(int32 index, TArray<uint32>& cells, int32& latencySteps)
{
    check(IsInGameThread());
    if (!State || !State->ParticleFields.IsValidIndex(index) || !State->ParticleFields[index]->Consume(cells, latencySteps))
        return false;
    ++ParticleFieldDeliveries;
    return true;
}
