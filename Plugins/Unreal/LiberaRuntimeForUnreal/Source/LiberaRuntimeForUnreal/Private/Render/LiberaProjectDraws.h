#pragma once

#include "Render/LiberaRenderers.h"
#include "UObject/StrongObjectPtr.h"
#include "liberafx/engine/Renderer/LbRendererFrame.h"

#include <memory>

class FLiberaEffectPlay;

// #302 one draw of a project's own renderer in one scope instance. Core fills the frame while the effects are drawn; the project's code
// is called after all of them (CallWaiting), as it may stop or destroy any effect, also this one. Game thread.
class FLiberaProjectDraw final : public TSharedFromThis<FLiberaProjectDraw>
{
public:
    struct FEntry
    {
        FGuid TypeId;
        FLiberaRenderers::FFactory Factory;
        bool bFailed = false; // its factory gives nothing, and the log says so
    };
    // Who draws it; null: nobody.
    static TSharedPtr<FEntry> Find(const liberafx::draw::ProjectRenderer& renderer);
    // Why it is left out.
    static FString Missing(const liberafx::draw::ProjectRenderer& renderer);

    FLiberaProjectDraw(ULiberaEffectComponent& effect, TSharedRef<const liberafx::draw::Draw> draw, UMaterialInterface* material, int32 globalOrder);
    ~FLiberaProjectDraw();

    // Before the frame is read: the frame to fill. Null when nobody draws this card, or its code is running just now.
    liberafx::draw::RendererFrame* Frame(liberafx::Result& result);
    void Wait(); // the frame is filled or cleared: its code is called after the effects
    void Hide(); // nothing of it may be seen
    void Leave(); // the instance is over
    static void CallWaiting();
    static void EndOf(const FString& name); // running draws of a name that is not registered any more

private:
    void Call();
    void Begin();
    void End();

    TWeakObjectPtr<ULiberaEffectComponent> Effect;
    TSharedRef<const liberafx::draw::Draw> Draw;
    TStrongObjectPtr<UMaterialInterface> Material;
    int32 GlobalOrder = 0;
    std::unique_ptr<liberafx::draw::RendererFrame> Read;
    TSharedPtr<FEntry> Entry;
    TUniquePtr<ILiberaRenderer> Code;
    TWeakObjectPtr<USceneComponent> Parent;
    uint64 Version = 0;
    bool bQueued = false, bCalling = false, bOver = false;
};

// Of a render batch: the draw goes with it.
struct FLiberaProjectDrawOwner final
{
    explicit FLiberaProjectDrawOwner(TSharedRef<FLiberaProjectDraw> draw) : Draw(MoveTemp(draw)) {}
    ~FLiberaProjectDrawOwner() { Draw->Leave(); }
    FLiberaProjectDrawOwner(const FLiberaProjectDrawOwner&) = delete;
    FLiberaProjectDrawOwner& operator=(const FLiberaProjectDrawOwner&) = delete;
    TSharedRef<FLiberaProjectDraw> Draw;
};
