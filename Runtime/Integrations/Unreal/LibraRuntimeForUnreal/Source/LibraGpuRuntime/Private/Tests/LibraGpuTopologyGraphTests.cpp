#include "Misc/AutomationTest.h"
#include "LibraGpuRibbonDeliveryReader.h"
#include "LibraGpuTopologyGraph.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FLibraGpuTopologyGraphDeliveryTest,
    "Libra.GPU.Delivery.TopologyGraphAndLargeTrail",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLibraGpuTopologyGraphDeliveryTest::RunTest(const FString& Parameters)
{
    const FGuid ProjectId = FGuid::NewGuid();
    const FGuid SystemId = FGuid::NewGuid();
    const FGuid RendererId = FGuid::NewGuid();
    const FGuid MaterialId = FGuid::NewGuid();
    const FGuid TopoSpatialId = FGuid::NewGuid();
    const FGuid TopoPathId = FGuid::NewGuid();
    const FGuid TopoPropId = FGuid::NewGuid();
    const FString Hash64 = FString::ChrN(64, TEXT('a'));

    const FString JsonText = FString::Printf(TEXT(
        "{"
        "\"format\":\"LFGD\","
        "\"version\":1,"
        "\"descriptor\":{"
            "\"projectId\":\"%s\","
            "\"systemId\":\"%s\","
            "\"rendererId\":\"%s\","
            "\"materialResourceId\":\"%s\","
            "\"rendererFlowId\":\"ribbon\","
            "\"programId\":\"gpu_topo_100k\","
            "\"contentHash\":\"%s\","
            "\"sourceHash\":\"%s\","
            "\"capacity\":100000,"
            "\"scope\":\"Root\","
            "\"space\":\"World\","
            "\"policy\":\"gpu-particle-trail-root-spawn-update-v1\","
            "\"mode\":\"Single\","
            "\"up\":\"Y\","
            "\"uv\":\"Stretch\","
            "\"width\":\"ParticleSizeX\","
            "\"color\":\"ParticleRgba\","
            "\"engine\":\"Unreal\","
            "\"bindingFormat\":\"unreal.object-path\","
            "\"bindingValue\":\"/Game/FX/M_Ribbon.M_Ribbon\","
            "\"materialContract\":\"unreal.gpu-unlit-translucent-rgba-uv0-v1\","
            "\"widthProfile\":null,"
            "\"widthWave\":null,"
            "\"trail\":{\"maxParticles\":100000,\"maxPoints\":32,\"minDistance\":0.1},"
            "\"topologyGraphPlan\":{"
                "\"particleCapacity\":100000,"
                "\"threadsPerGroup\":64,"
                "\"dispatchGroupsX\":1563,"
                "\"totalEstimatedSegments\":2400000,"
                "\"passes\":["
                    "{\"passIndex\":0,\"topologyId\":\"%s\",\"kind\":3,\"parentPassIndices\":[],\"dispatchGroupsX\":1563,\"threadsX\":100032,\"usesSpatialHashGrid\":true,\"estimatedSegmentCapacity\":800000},"
                    "{\"passIndex\":1,\"topologyId\":\"%s\",\"kind\":6,\"parentPassIndices\":[0],\"dispatchGroupsX\":1563,\"threadsX\":100032,\"usesSpatialHashGrid\":false,\"estimatedSegmentCapacity\":800000},"
                    "{\"passIndex\":2,\"topologyId\":\"%s\",\"kind\":7,\"parentPassIndices\":[1],\"dispatchGroupsX\":1563,\"threadsX\":100032,\"usesSpatialHashGrid\":false,\"estimatedSegmentCapacity\":800000}"
                "]"
            "}"
        "},"
        "\"program\":{\"version\":3}"
        "}"),
        *ProjectId.ToString(EGuidFormats::DigitsWithHyphensLower),
        *SystemId.ToString(EGuidFormats::DigitsWithHyphensLower),
        *RendererId.ToString(EGuidFormats::DigitsWithHyphensLower),
        *MaterialId.ToString(EGuidFormats::DigitsWithHyphensLower),
        *Hash64,
        *Hash64,
        *TopoSpatialId.ToString(EGuidFormats::DigitsWithHyphensLower),
        *TopoPathId.ToString(EGuidFormats::DigitsWithHyphensLower),
        *TopoPropId.ToString(EGuidFormats::DigitsWithHyphensLower));

    TSharedPtr<FJsonObject> Root;
    const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(JsonText);
    TestTrue(TEXT("Valid JSON"), FJsonSerializer::Deserialize(Reader, Root) && Root.IsValid());

    FLibraGpuRibbonDelivery Delivery;
    TSharedPtr<FJsonObject> Program;
    FString Error;
    const bool bOk = LibraGpuPrivate::ReadRibbonEnvelope(
        Root, ProjectId, SystemId, Delivery, Program, Error,
        /*diagnostic=*/false, /*planes=*/1, /*widthProfile=*/true, /*trail=*/true);

    TestTrue(FString::Printf(TEXT("ReadRibbonEnvelope failed: %s"), *Error), bOk);
    TestEqual(TEXT("Capacity 100k"), Delivery.Capacity, 100000);
    TestEqual(TEXT("TrailPoints 32"), Delivery.TrailPoints, 32u);
    TestTrue(TEXT("TopologyGraphPlan valid"), Delivery.TopologyGraphPlan.bValid);
    TestEqual(TEXT("TopologyGraphPlan passes"), Delivery.TopologyGraphPlan.Passes.Num(), 3);
    return bOk && !HasAnyErrors();
}

#endif
