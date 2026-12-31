#if WITH_DEV_AUTOMATION_TESTS
#include "LiberaEditorAssetAdapter.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

// #103 Engine Mesh preview over the engine connection: asset_mesh returns the Static Mesh's positions, normals and
// triangles in mesh space (a Skeletal Mesh in its reference pose) with Unreal's basis (axes 2,3,1, 100 units a metre), for the editor's Point Set viewer.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEngineMeshPreviewTest, "Libera.Editor.EngineMeshPreview",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaEngineMeshPreviewTest::RunTest(const FString &)
{
    auto ask = [](const FString &path)
    {
        const auto text = FLiberaEditorAssetAdapter::ProcessRequest(FString::Printf(
            TEXT("{\"type\":\"asset_mesh\",\"requestId\":\"7a1d3c52-9f0e-4b8a-a1c2-3d4e5f607182\",\"path\":\"%s\"}"), *path));
        auto reply = TSharedPtr<FJsonObject>{};
        FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), reply);
        return reply;
    };
    auto decode = [](const TSharedPtr<FJsonObject> &reply, const TCHAR *field)
    {
        TArray<uint8> bytes;
        FBase64::Decode(reply->GetStringField(field), bytes);
        return bytes;
    };
    const auto reply = ask(TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestTrue(TEXT("Reply parses"), reply.IsValid())) return false;
    TestEqual(TEXT("Operation"), reply->GetStringField(TEXT("operation")), FString(TEXT("mesh")));
    TestTrue(TEXT("No error"), reply->HasTypedField<EJson::Null>(TEXT("error")));
    const auto positions = decode(reply, TEXT("positions"));
    const auto normals = decode(reply, TEXT("normals"));
    const auto indices = decode(reply, TEXT("indices"));
    const auto points = positions.Num() / 12;
    AddInfo(FString::Printf(TEXT("points %d, triangles %d, source %d"), points, indices.Num() / 12,
                            static_cast<int32>(reply->GetNumberField(TEXT("sourceTriangles")))));
    TestTrue(TEXT("Points"), points >= 8 && positions.Num() % 12 == 0);
    TestEqual(TEXT("A normal per point"), normals.Num(), positions.Num());
    TestEqual(TEXT("Every source triangle is sent"), indices.Num() / 12, static_cast<int32>(reply->GetNumberField(TEXT("sourceTriangles"))));
    auto extent = 0.0f;
    for (auto i = 0; i < points * 3; ++i) extent = FMath::Max(extent, FMath::Abs(reinterpret_cast<const float *>(positions.GetData())[i]));
    TestEqual(TEXT("The cube is 100 cm in mesh space"), extent, 50.0f);
    const auto axes = reply->GetArrayField(TEXT("axes"));
    TestTrue(TEXT("Unreal basis"), axes.Num() == 3 && axes[0]->AsNumber() == 2 && axes[1]->AsNumber() == 3 && axes[2]->AsNumber() == 1 &&
                                       reply->GetNumberField(TEXT("unitsPerMetre")) == 100);
    // A Skeletal Mesh previews its reference pose (SkeletalCube: 25.2 cm, standing on the origin).
    const auto skeletal = ask(TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
    if (!TestTrue(TEXT("Skeletal reply parses"), skeletal.IsValid())) return false;
    TestTrue(FString::Printf(TEXT("Skeletal: no error (%s)"), skeletal->HasTypedField<EJson::String>(TEXT("error")) ? *skeletal->GetStringField(TEXT("error")) : TEXT("")),
             skeletal->HasTypedField<EJson::Null>(TEXT("error")));
    if (skeletal->HasTypedField<EJson::String>(TEXT("positions")))
    {
        const auto skeletalPositions = decode(skeletal, TEXT("positions"));
        const auto skeletalIndices = decode(skeletal, TEXT("indices"));
        auto low = FVector3f(1e9f), high = FVector3f(-1e9f);
        const auto *p = reinterpret_cast<const float *>(skeletalPositions.GetData());
        for (auto i = 0; i + 2 < skeletalPositions.Num() / 4; i += 3)
        {
            low = FVector3f::Min(low, FVector3f(p[i], p[i + 1], p[i + 2]));
            high = FVector3f::Max(high, FVector3f(p[i], p[i + 1], p[i + 2]));
        }
        AddInfo(FString::Printf(TEXT("skeletal points %d, triangles %d, bounds %s .. %s"), skeletalPositions.Num() / 12,
                                skeletalIndices.Num() / 12, *low.ToString(), *high.ToString()));
        TestEqual(TEXT("Skeletal: every source triangle is sent"), skeletalIndices.Num() / 12,
                  static_cast<int32>(skeletal->GetNumberField(TEXT("sourceTriangles"))));
        TestTrue(TEXT("Skeletal: the cube's reference pose"), skeletalIndices.Num() >= 12 * 12 && FMath::IsNearlyEqual(high.X - low.X, 25.2f, 0.1f) &&
                                                                  FMath::IsNearlyEqual(low.Z, 0.0f, 0.1f));
    }
    const auto missing = ask(TEXT("/Engine/BasicShapes/NoSuchMesh.NoSuchMesh"));
    TestTrue(TEXT("A missing mesh is an error"), missing.IsValid() && missing->HasTypedField<EJson::String>(TEXT("error")));
    return !HasAnyErrors();
}
#endif
