// Fluid Field (docs/design/field-kinds.md §7.1): a tagged Fluid 2D / 3D's coarse grid for Collect Libera Fluids.
#include "LiberaGpuEffectRuntime.h"
#include "LiberaGpuState.h"

static void PlaceLiberaFluidField(FLiberaGpuFluidField& field, const liberafx::gpu::FluidFieldGrid& grid,
    const liberafx::gpu::FluidFieldGrid& gpuGrid)
{
    for (auto axis = 0; axis < 3; ++axis)
    {
        field.BoxMin[axis] = grid.boxMin[axis];
        field.BoxSize[axis] = grid.boxSize[axis];
        field.GpuDims[axis] = gpuGrid.dims[axis];
        field.GpuBoxMin[axis] = gpuGrid.boxMin[axis];
        field.GpuBoxSize[axis] = gpuGrid.boxSize[axis];
    }
}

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
        PlaceLiberaFluidField(FluidConfiguration->FluidField, grid,
            liberafx::gpu::kLbFluid2DFieldGrid(settings, liberafx::gpu::kLbFluidFieldGpuLimit));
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
        PlaceLiberaFluidField(Fluid3DConfiguration->FluidField, grid,
            liberafx::gpu::kLbFluid3DFieldGrid(Fluid3DConfiguration->Settings, liberafx::gpu::kLbFluidFieldGpuLimit));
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
    const auto* field = GetFluidField();
    if (!field) return false;
    for (auto axis = 0; axis < 3; ++axis)
    {
        boxMin[axis] = field->BoxMin[axis];
        boxSize[axis] = field->BoxSize[axis];
    }
    return true;
}

std::array<double, 16> ULiberaGpuEffectRuntime::GetFluidDomainToEffect() const
{
    auto placed = FMatrix44f::Identity;
    if (const auto* flat = FluidConfiguration.Get())
        placed = FLiberaGpuFluid2DConfiguration::DomainToEffect(
            FLiberaGpuFluid2DConfiguration::DomainToHost(flat->LocalToWorld, flat->Settings.model), flat->EffectToHost, flat->SizeScale);
    else if (Fluid3DConfiguration) placed = Fluid3DConfiguration->DomainToEffect();
    auto matrix = std::array<double, 16>{};
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) matrix[row * 4 + column] = placed.M[row][column];
    return matrix;
}

void ULiberaGpuEffectRuntime::SetFluidFieldReaders(uint32 readers)
{
    if (State && State->FluidField) State->FluidField->Readers.store(readers);
}

void ULiberaGpuEffectRuntime::SetFluidGrid(uint32 grid)
{
    if (State && State->FluidField) State->FluidField->GridId.store(grid);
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
