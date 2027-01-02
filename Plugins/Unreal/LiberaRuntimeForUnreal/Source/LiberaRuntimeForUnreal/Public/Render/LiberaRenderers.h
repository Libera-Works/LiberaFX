// #302 (docs/site/project-renderers.md) a project's own renderer: one class, and one line that registers it by the name in its card's
// file. Game thread.
#pragma once

#include "CoreMinimal.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtr.h"

class ULiberaEffectComponent;
class UMaterialInterface;
class USceneComponent;
namespace liberafx::draw { class RendererFrame; struct Draw; }

// What stays the same for one draw. It may be kept.
struct LIBERARUNTIMEFORUNREAL_API FLiberaRendererSetup
{
    TWeakObjectPtr<ULiberaEffectComponent> Effect;
    // Attach your components to it. It stands at the instance's origin and does not turn or scale, so a position of the frame is a
    // relative location. It is destroyed with the draw, and what is attached to it too.
    TWeakObjectPtr<USceneComponent> Parent;
    // The Engine Material on the card's Material pin with its inputs set, or null. It lives until End.
    TWeakObjectPtr<UMaterialInterface> Material;
    int32 GlobalOrder = 0; // of the card's Sort Group, for TranslucencySortPriority

    // The card's parameters by their id.
    double Float(const TCHAR* id, double fallback = 0) const;
    int32 Int(const TCHAR* id, int32 fallback = 0) const;
    bool Bool(const TCHAR* id, bool fallback = false) const;
    FVector4 Vector(const TCHAR* id, const FVector4& fallback = FVector4(0, 0, 0, 0)) const; // 2 to 4 numbers
    FString Text(const TCHAR* id, const FString& fallback = FString()) const;

private:
    friend struct FLiberaRendererValues;
    struct FValue
    {
        FVector4 Numbers = FVector4(0, 0, 0, 0);
        FString Text;
        bool bText = false;
    };
    const FValue* Find(const TCHAR* id, bool text) const;
    TMap<FString, FValue> Values;
};

// The living particles of one draw in one frame, in Unreal's axes and units. It and its arrays are good until Draw returns.
class LIBERARUNTIMEFORUNREAL_API FLiberaRendererFrame final
{
public:
    explicit FLiberaRendererFrame(const liberafx::draw::RendererFrame& frame) : Frame(frame) {}
    FLiberaRendererFrame(const FLiberaRendererFrame&) = delete;
    FLiberaRendererFrame& operator=(const FLiberaRendererFrame&) = delete;

    // 0: nothing may be seen now. Hide everything.
    int32 Count() const;
    FVector Origin() const;
    FMatrix DrawMatrix() const; // in the world; the positions have it already
    bool HasCamera() const;     // the card's Render Graph reads the camera, and there is one
    FTransform CameraToWorld() const;
    bool HasBounds() const;
    FBox Bounds() const; // relative to Origin; it does not know how large the drawing is

    // One output of the card's Render Graph by its id: float, FVector2f, FVector3f or FLinearColor, as the output has 1 to 4 numbers.
    // Empty, with an error in the log, when there is none or T does not fit.
    template <class T>
    TConstArrayView<T> Column(const TCHAR* id) const
    {
        static_assert(sizeof(T) % sizeof(float) == 0 && alignof(T) == alignof(float), "a column is read as floats");
        const auto* values = reinterpret_cast<const T*>(Read(id, sizeof(T) / sizeof(float))); // it sets LastCount, so it comes first
        return TConstArrayView<T>(values, LastCount);
    }
    TConstArrayView<uint64> Ids() const; // the same number while a particle lives
    TConstArrayView<float> Ages() const;
    TConstArrayView<float> Lives() const;

private:
    const float* Read(const TCHAR* id, int32 width) const;
    const liberafx::draw::RendererFrame& Frame;
    mutable int32 LastCount = 0;
};

// Each draw of each playing instance has an object of its own. It is called after the effects of a frame have read their particles, so
// Draw may stop or destroy any effect.
class ILiberaRenderer
{
public:
    virtual ~ILiberaRenderer() = default;
    virtual void Begin(const FLiberaRendererSetup& setup) {}
    virtual void Draw(const FLiberaRendererFrame& frame) = 0; // once a frame
    virtual void End() {}                                     // only frees what this object made
};

class LIBERARUNTIMEFORUNREAL_API FLiberaRenderers final
{
public:
    using FFactory = TFunction<TUniquePtr<ILiberaRenderer>()>;
    // name and typeId: the fields "renderer" and "typeId" of the card's file. Also while effects play; the last one of a name wins.
    // False, with an error in the log: a value is not valid.
    static bool Register(const FString& name, const FString& typeId, FFactory factory);
    // In ShutdownModule. Its running draws end at once. False: it was not registered.
    static bool Unregister(const FString& name);
};
