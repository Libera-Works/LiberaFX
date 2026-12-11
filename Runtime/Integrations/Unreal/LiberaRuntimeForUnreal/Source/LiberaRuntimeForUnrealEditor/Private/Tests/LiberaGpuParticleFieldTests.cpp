#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "LiberaGpuEffectAsset.h"
#include "Misc/AutomationTest.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "liberafx/LbParticleField.h"

// Particle Field (#120, docs/design/field-kinds.md §10.6): the GPU program's particleFields entries are read with the
// bounds the shader and the native host share, and the grid rows map a Draw Matrix the way the CPU gather does.
// Fixture-free; the GPU gather itself runs in the integrator's real-RHI pass.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaGpuParticleFieldReadTest, "Libera.Runtime.GpuParticleFieldRead",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
TSharedPtr<FJsonObject> ParticleFieldJson(const TCHAR* entries)
{
    TSharedPtr<FJsonObject> object;
    const auto reader = TJsonReaderFactory<>::Create(FString::Printf(TEXT("{\"particleFields\":%s}"), entries));
    return FJsonSerializer::Deserialize(reader, object) ? object : nullptr;
}
}

bool FLiberaGpuParticleFieldReadTest::RunTest(const FString &)
{
    TArray<FLiberaGpuParticleFieldGather> gathers;
    FString error;
    const auto valid = ParticleFieldJson(TEXT("[{\"field\":3,\"boxMin\":[-2,-2,-1],\"cell\":0.5,\"dims\":[8,8,4],\"channel\":1,")
                                         TEXT("\"customOffset\":0,\"customWidth\":0},{\"field\":4,\"boxMin\":[0,0,0],\"cell\":1,")
                                         TEXT("\"dims\":[2,2,2],\"channel\":2,\"customOffset\":4,\"customWidth\":3}]"));
    if (!TestTrue(TEXT("Valid entries read"), valid.IsValid() && LiberaReadGpuParticleFields(valid, 8, gathers, error)) ||
        !TestEqual(TEXT("Both entries"), gathers.Num(), 2))
        return false;
    TestEqual(TEXT("Field row"), gathers[0].Field, 3);
    TestEqual(TEXT("Dims"), gathers[0].Dims, FIntVector(8, 8, 4));
    TestEqual(TEXT("Cells"), gathers[0].CellCount(), 256);
    TestEqual(TEXT("Velocity has no custom lanes"), gathers[1].CustomWidth + gathers[0].CustomWidth, 3);
    TestEqual(TEXT("Attribute offset"), gathers[1].CustomOffset, 4);

    const TCHAR* const invalid[] = {
        TEXT("[]"),
        TEXT("[{\"field\":0,\"boxMin\":[0,0,0],\"cell\":1,\"dims\":[65,1,1],\"channel\":0}]"),
        TEXT("[{\"field\":0,\"boxMin\":[0,0,0],\"cell\":1,\"dims\":[64,64,64],\"channel\":0}]"),
        TEXT("[{\"field\":0,\"boxMin\":[0,0,0],\"cell\":1,\"dims\":[1,1,1],\"channel\":2,\"customOffset\":7,\"customWidth\":3}]"),
        TEXT("[{\"field\":0,\"boxMin\":[0,0,0],\"cell\":1,\"dims\":[1,1,1],\"channel\":0,\"customWidth\":1}]"),
        TEXT("[{\"field\":0,\"boxMin\":[0,0,0],\"cell\":1,\"dims\":[1,1,1],\"channel\":3}]"),
        TEXT("[{\"field\":0,\"boxMin\":[0,0,0],\"cell\":1,\"dims\":[1,1,1],\"channel\":0,\"extra\":1}]"),
    };
    for (const auto* text : invalid)
    {
        const auto json = ParticleFieldJson(text);
        TestFalse(FString::Printf(TEXT("Rejects %s"), text), json.IsValid() && LiberaReadGpuParticleFields(json, 8, gathers, error));
    }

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
