// Fluid Field (docs/design/field-kinds.md §7.1): a tagged Fluid 2D / 3D's coarse grid for Collect Libera Fluids.
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuState.h"

bool ULiberaGpuEffectRuntime::SetFluidField(const FLiberaGpuFluidField& field)
{
    check(IsInGameThread());
    if (FluidConfiguration)
    {
        const auto& settings = FluidConfiguration->Settings;
        const auto grid = liberafx::gpu::kLbFluid2DFieldGrid(settings);
        if (field.IsSource() && (field.Factor != int32(grid.factor) || field.Dims != FIntVector(grid.dims[0], grid.dims[1], grid.dims[2])))
        {
            LastError = TEXT("The Fluid Field grid does not match the Fluid 2D settings.");
            return false;
        }
        FluidConfiguration->FluidField = field;
        return true;
    }
    if (Fluid3DConfiguration)
    {
        const auto grid = liberafx::gpu::kLbFluid3DFieldGrid(Fluid3DConfiguration->Settings);
        if (field.IsSource() && (field.Factor != int32(grid.factor) || field.Dims != FIntVector(grid.dims[0], grid.dims[1], grid.dims[2])))
        {
            LastError = TEXT("The Fluid Field grid does not match the Fluid 3D settings.");
            return false;
        }
        Fluid3DConfiguration->FluidField = field;
        return true;
    }
    LastError = TEXT("A Fluid Field needs a configured Fluid 2D or Fluid 3D.");
    return false;
}

const FLiberaGpuFluidField* ULiberaGpuEffectRuntime::GetFluidField() const
{
    const auto* field = FluidConfiguration ? &FluidConfiguration->FluidField
        : Fluid3DConfiguration ? &Fluid3DConfiguration->FluidField : nullptr;
    return field && field->IsSource() ? field : nullptr;
}

bool ULiberaGpuEffectRuntime::GetFluidFieldBox(double boxMin[3], double boxSize[3]) const
{
    if (!GetFluidField()) return false;
    const auto grid = FluidConfiguration ? liberafx::gpu::kLbFluid2DFieldGrid(FluidConfiguration->Settings)
                                         : liberafx::gpu::kLbFluid3DFieldGrid(Fluid3DConfiguration->Settings);
    for (auto axis = 0; axis < 3; ++axis)
    {
        boxMin[axis] = grid.boxMin[axis];
        boxSize[axis] = grid.boxSize[axis];
    }
    return true;
}

void ULiberaGpuEffectRuntime::SetFluidFieldEnabled(bool enabled)
{
    if (State && State->FluidField) State->FluidField->bEnabled.store(enabled);
}

bool ULiberaGpuEffectRuntime::ConsumeFluidField(TArray<float>& cells, std::array<double, 16>& domainToEffect, int32& latencySteps)
{
    if (!State || !State->FluidField || !State->FluidField->Consume(cells, domainToEffect, latencySteps)) return false;
    ++FluidFieldDeliveries;
    LastFluidFieldSpeed = 0;
    for (auto index = 0; index + 3 < cells.Num(); index += 4)
        LastFluidFieldSpeed = FMath::Max(LastFluidFieldSpeed, FVector3f(cells[index], cells[index + 1], cells[index + 2]).Size());
    return true;
}
