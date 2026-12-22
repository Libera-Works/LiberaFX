#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "liberafx/engine/Fields/LbParticleField.h"

// Particle Field (#120, docs/design/field-kinds.md §10.6): Core reads the GPU program's particleFields entries
// (liberafx::gpu_payload, Core/tests/Gpu/GpuPayloadTests.cpp); here the grid rows map a Draw Matrix the way the CPU
// gather does. Fixture-free; the GPU gather itself runs in the integrator's real-RHI pass.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuParticleFieldReadTest, "Libera.Runtime.GpuParticleFieldRead",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaGpuParticleFieldReadTest::RunTest(const FString &)
{
    // Grid rows: a Draw Matrix translating by (1, 2, 3) over a box at (-2, -2, -1) with 0.5 m cells.
    const double draw[16] = {1, 0, 0, 1, 0, 1, 0, 2, 0, 0, 1, 3, 0, 0, 0, 1};
    const double boxMin[3] = {-2, -2, -1};
    float rows[12];
    if (!TestTrue(TEXT("Grid rows"), liberafx::particle_field::gridFromSimulation(draw, boxMin, 0.5, rows))) return false;
    TestEqual(TEXT("Scale"), rows[0], 2.0f);
    TestEqual(TEXT("X offset"), rows[3], 6.0f);
    TestEqual(TEXT("Y offset"), rows[7], 8.0f);
    TestEqual(TEXT("Z offset"), rows[11], 8.0f);
    return true;
}
#endif
