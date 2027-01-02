#pragma once

#include "CoreMinimal.h"
#include "PrimitiveComponentId.h"
#include "liberafx/engine/Renderer/LbDecalBox.h"
#include "liberafx/engine/Renderer/LbDrawPlacement.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"

// Draw order (#130, docs/design/sort-order.md §2) and bounds (#133, docs/design/bounds.md) of one renderer entry.
// Unreal sorts translucent primitives by TranslucencySortPriority, then by the distance from the view origin to the
// primitive's bounds origin plus TranslucencySortDistanceOffset; there is no sort point apart from the bounds. So a
// sorted Framebuffer draw gets scene bounds centred on its anchor (the scope owner's position: the effect owner's
// root component; Spawnable instances have no position of their own yet), grown to contain its true box, the offset
// -order x epsilon (one stack position moves the draw 1 mm toward the camera) and its Sort Group's Global Order as
// priority. Culling stays correct (the anchor box contains the true box) but is looser far from the owner.
enum class ELiberaBoundsMode : uint8
{
    // No "bounds" in a GPU renderer binding: the measured bounds as before #133.
    Legacy,
    // The measured bounds of the drawn geometry, grown by the padding.
    Auto,
    // The authored box (centre and half size in the scope owner's effect space), grown by the padding.
    Fixed,
    // #128: the authored box (half size Extent, effect axes without rotation) centred at the drawing camera's
    // position + Center, grown by the padding; re-resolved every frame as the camera moves.
    Camera,
};

// #262 (instance-matrix.md): a Spawnable instance's anchor in host world, shared by the instance's primitives and LOD
// scope and refreshed every update (its Instance Matrix translation). Without one (the effect root) the anchor is the
// owner's position.
struct FLiberaInstanceAnchor
{
    FVector Position = FVector::ZeroVector;
};

// #285 (LiberaDrawViews.h): which views draw a primitive that was built for one view of several: Keys are the views its
// draw has render data for, Index its own. A view not in Keys draws index 0. Empty Keys: every view.
struct FLiberaViewFilter
{
    TArray<uint64> Keys;
    int32 Index = 0;
    bool IsSplit() const { return !Keys.IsEmpty(); }
    bool Shows(uint64 key) const
    {
        if (Keys.IsEmpty()) return true;
        const auto found = Keys.Find(key);
        return (found == INDEX_NONE ? 0 : found) == Index;
    }
    bool operator==(const FLiberaViewFilter& other) const { return Index == other.Index && Keys == other.Keys; }
};

struct FLiberaDrawPlacement
{
    // #262: the instance this renderer draws for (null: the effect root, anchored at the owner).
    TSharedPtr<const FLiberaInstanceAnchor> Anchor;
    // One stack position in Unreal units: Core's 1 mm in the owner's units per metre (#139, #162), set by the
    // render state from the component's basis; 0.1 cm with the default basis.
    float Epsilon = static_cast<float>(liberafx::host::sortOffset(1, liberafx::CoordinateBasis::unreal()));

    // A Framebuffer entry with draw-order data (target.order): bounds centred on the anchor, sort offset.
    bool bSorted = false;
    // target.order (dense rank in scope x target x group), target.group and that group's Global Order.
    int32 Order = 0;
    int32 Group = 0;
    int32 Priority = 0;
    // #132: a Render Texture target's slot (None for the Framebuffer) and blend override (-1: the slot's blend). A
    // primitive created with a slot stays out of the scene's passes and draws its meshes into the slot instead.
    FName Slot;
    int8 SlotBlend = -1;
    bool bCastShadows = false; // #647: a model or a metaball whose card says so
    ELiberaBoundsMode BoundsMode = ELiberaBoundsMode::Legacy;
    // Metres in the scope owner's effect space.
    double Padding = 0;
    FVector Center = FVector::ZeroVector;
    FVector Extent = FVector::ZeroVector;
    // #128: the Render View the renderer's scope draws into, and its token (LiberaRenderViewTokens.h). The proxy hides
    // itself from views whose HiddenPrimitives hold the token.
    FName View = FName(TEXT("Game"));
    FPrimitiveComponentId ViewToken;
    // #146/#185: the token of the renderer's quality / LOD entry (LiberaLodViews.h); invalid = every tier and band.
    // The proxy hides itself from views whose HiddenPrimitives hold it.
    FPrimitiveComponentId LodToken;
    int32 LodEntry = -1;
    // #249 (quality-lod.md §8.2.8): the token of the LOD Fade variant whose render data this primitive draws (variant 0
    // unless the draw builds one set per group of views; LiberaLodViews::FadeToken). Hidden in the other groups' views.
    FPrimitiveComponentId FadeToken;
    // #285: the views this primitive was built for; while it is split per view its FadeToken does not count (each view's
    // render data has that view's LOD Fade).
    FLiberaViewFilter Views;
    // #265 draw batching: a batch of several effects' draws sorts at the centre of its members' anchors (each member
    // keeps its own anchor for its order inside the batch). Unset = the owner's anchor.
    TOptional<FVector> BatchAnchor;

    float SortDistanceOffset() const { return bSorted ? -static_cast<float>(Order) * Epsilon : 0.f; }
    int32 SortPriority() const { return FMath::Clamp(Priority, int32(MIN_int16), int32(MAX_int16)); }
    int32 DecalOrder() const { return liberafx::decal::sortOrder(Priority, static_cast<std::uint32_t>(Order)); } // #647
    // Whether the scene bounds differ from the measured ones.
    bool ChangesBounds() const { return bSorted || BoundsMode != ELiberaBoundsMode::Legacy; }
    // The scene bounds of a draw of owner (a ULiberaEffectComponent) whose geometry measured `measured` (host world).
    FBoxSphereBounds Resolve(const UObject* owner, const FBoxSphereBounds& measured) const;
    // The true box before anchoring: measured (Legacy), measured + padding (Auto), the authored box + padding (Fixed)
    // or the authored box + padding at the drawing camera (Camera).
    FBox TrueBox(const UObject* owner, const FBox& measured) const;
    // #413: host world to the space the authored box is given in (that of the owner without one, or around the drawing
    // camera), the inverse of what TrueBox does with the box, and the drawing camera there. False when there is no such space.
    bool WorldToBox(const UObject* owner, FMatrix& matrix, FVector& eye) const;
};

namespace LiberaDrawPlacement
{
// #127/#128: the Render View a scope draws into (Core's renderView; an invalid name is logged once and draws into
// Game). Views draw it when their camera carries the name (LiberaRenderViewTokens.h). playView (#580): what the game chose
// for the play in place of Game (empty: nothing).
FName RenderView(const FString& name, const FString& playView);
// A renderer's placement from Core's draw description (#139): Framebuffer targets sort by their order with their
// Sort Group's Global Order as priority; Render Texture targets draw into their slot (blend override or -1).
void FromDescription(const liberafx::draw::Target& target, const liberafx::draw::Bounds& bounds,
    FLiberaDrawPlacement& placement);
// A Render Texture target's blend override as ELiberaRenderTargetBlend (-1: the slot's own blend).
int8 SlotBlendIndex(liberafx::draw::SlotBlend blend);
// The anchor (scope owner's position, host world) and the effect space -> host world matrix of an effect component.
bool OwnerFrame(const UObject* owner, FVector& anchor, FMatrix& effectToWorld);
// The owner's own transform for Core, without the effect's axes. False without an owner.
bool OwnerToWorld(const UObject* owner, liberafx::host::HostTransform& out);
// #262: OwnerFrame with the anchor of instance (when set) in place of the owner's position.
bool AnchorFrame(const UObject* owner, const FLiberaInstanceAnchor* instance, FVector& anchor, FMatrix& effectToWorld);
// The smallest box centred on anchor that contains box.
FBoxSphereBounds Anchored(const FVector& anchor, const FBox& box);
}
