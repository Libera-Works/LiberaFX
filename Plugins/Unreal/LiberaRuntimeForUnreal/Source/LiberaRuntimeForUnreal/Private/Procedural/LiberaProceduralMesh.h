// The static mesh that the instanced model renderers draw for a generated model, and the change from effect space to the host's.
#pragma once
#include "CoreMinimal.h"
#include "Engine/StaticMesh.h"
#include "liberafx/engine/Procedural/LbModelBuffers.h"
#include "RenderCommandFence.h"
#include "UObject/StrongObjectPtr.h"

namespace LiberaProceduralMesh
{
// view in host units with its winding, moved by -pivot: an instance's transform then places the model by its pivot. Both UV
// channels and one material slot. Null and error when the engine cannot build it.
LIBERARUNTIMEFORUNREAL_API UStaticMesh* Build(const LiberaProceduralModelView& view, const liberafx::CoordinateBasis& basis, FString& error);
}

// #394: the mesh of one Procedural Model. A model that moves writes its new vertices into the buffers of the mesh it has: the
// primitives that draw the mesh stay as they are. Another number of vertices or triangles gives a new mesh. Game thread.
class LIBERARUNTIMEFORUNREAL_API FLiberaProceduralMesh final
{
public:
    explicit FLiberaProceduralMesh(const liberafx::CoordinateBasis& basis);
    ~FLiberaProceduralMesh();
    // moves: the model can change while it plays. Null and error when the engine cannot build the mesh.
    UStaticMesh* Update(const LiberaProceduralModelView& view, bool moves, FString& error);

private:
    struct FUpload
    {
        TArray<LiberaProceduralModelVertex> Vertices;
        TArray<uint32> Indices;
        FRenderCommandFence Fence;
    };
    void Submit(FUpload& upload, const FBoxSphereBounds& bounds, bool triangles);

    liberafx::procedural_adapter::ModelWriter Writer;
    TStrongObjectPtr<UStaticMesh> Mesh;
    FUpload Uploads[3]; // read by the render thread until their fences pass
    uint32 NextUpload = 0;
};
