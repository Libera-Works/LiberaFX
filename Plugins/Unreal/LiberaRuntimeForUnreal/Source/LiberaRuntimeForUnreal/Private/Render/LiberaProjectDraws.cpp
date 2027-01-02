// #302 (docs/design/project-renderers.md §6): the list of a project's own renderers, and the calls of their code.
#include "LiberaProjectDraws.h"

#include "Components/SceneComponent.h"
#include "Containers/StaticArray.h"
#include "GameFramework/Actor.h"
#include "LiberaEffectComponent.h"
#include "Materials/MaterialInterface.h"

namespace
{
struct FList
{
    TMap<FString, TSharedPtr<FLiberaProjectDraw::FEntry>> Entries;
    TArray<TSharedRef<FLiberaProjectDraw>> Waiting;
    TArray<FLiberaProjectDraw*> Drawing; // those that have an object of the project
    uint64 Version = 1;
};
FList& List()
{
    check(IsInGameThread());
    static FList list;
    return list;
}
FString ToText(const std::string& text) { return FString(UTF8_TO_TCHAR(text.c_str())); }
// The bytes in the order in which the id is written.
FGuid ToGuid(const liberafx::draw::Id& id)
{
    auto words = TStaticArray<uint32, 4>{};
    for (auto index = 0; index < 4; ++index)
        words[index] = uint32(id[index * 4]) << 24 | uint32(id[index * 4 + 1]) << 16 | uint32(id[index * 4 + 2]) << 8 | uint32(id[index * 4 + 3]);
    return FGuid(words[0], words[1], words[2], words[3]);
}
FString ToText(const FGuid& id) { return id.ToString(EGuidFormats::DigitsWithHyphens).ToLower(); }
FVector ToVector(const std::array<double, 3>& value) { return FVector(value[0], value[1], value[2]); }
// Core's matrices are for column vectors, Unreal's for rows.
FMatrix ToMatrix(const std::array<double, 16>& rows)
{
    auto out = FMatrix::Identity;
    for (auto row = 0; row < 4; ++row)
        for (auto column = 0; column < 4; ++column) out.M[column][row] = rows[row * 4 + column];
    return out;
}
}

struct FLiberaRendererValues
{
    static void Read(const liberafx::draw::ProjectRenderer& renderer, FLiberaRendererSetup& out)
    {
        for (const auto& item : renderer.values)
        {
            auto& value = out.Values.Add(ToText(item.id));
            value.Numbers = FVector4(item.value[0], item.value[1], item.value[2], item.value[3]);
            value.bText = item.type == liberafx::draw::RendererValueType::String;
            value.Text = ToText(item.text);
        }
    }
};

const FLiberaRendererSetup::FValue* FLiberaRendererSetup::Find(const TCHAR* id, bool text) const
{
    const auto* value = Values.Find(id);
    return value && value->bText == text ? value : nullptr;
}

double FLiberaRendererSetup::Float(const TCHAR* id, double fallback) const
{
    const auto* value = Find(id, false);
    return value ? value->Numbers.X : fallback;
}

int32 FLiberaRendererSetup::Int(const TCHAR* id, int32 fallback) const
{
    const auto* value = Find(id, false);
    return value ? static_cast<int32>(value->Numbers.X) : fallback;
}

bool FLiberaRendererSetup::Bool(const TCHAR* id, bool fallback) const
{
    const auto* value = Find(id, false);
    return value ? value->Numbers.X != 0 : fallback;
}

FVector4 FLiberaRendererSetup::Vector(const TCHAR* id, const FVector4& fallback) const
{
    const auto* value = Find(id, false);
    return value ? value->Numbers : fallback;
}

FString FLiberaRendererSetup::Text(const TCHAR* id, const FString& fallback) const
{
    const auto* value = Find(id, true);
    return value ? value->Text : fallback;
}

int32 FLiberaRendererFrame::Count() const { return static_cast<int32>(Frame.count()); }
FVector FLiberaRendererFrame::Origin() const { return ToVector(Frame.origin()); }
FMatrix FLiberaRendererFrame::DrawMatrix() const { return ToMatrix(Frame.drawMatrix()); }
bool FLiberaRendererFrame::HasCamera() const { return Frame.hasCamera(); }

// Core's columns are Right, Up, Forward and Position; Unreal's camera looks along X.
FTransform FLiberaRendererFrame::CameraToWorld() const
{
    const auto rows = ToMatrix(Frame.camera());
    return FTransform(FMatrix(rows.GetUnitAxis(EAxis::Z), rows.GetUnitAxis(EAxis::X), rows.GetUnitAxis(EAxis::Y), rows.GetOrigin()));
}

bool FLiberaRendererFrame::HasBounds() const { return Frame.hasBounds(); }
FBox FLiberaRendererFrame::Bounds() const { return FBox(ToVector(Frame.boundsMin()), ToVector(Frame.boundsMax())); }
TConstArrayView<uint64> FLiberaRendererFrame::Ids() const
{
    static_assert(sizeof(uint64) == sizeof(std::uint64_t));
    return TConstArrayView<uint64>(reinterpret_cast<const uint64*>(Frame.ids()), Count());
}
TConstArrayView<float> FLiberaRendererFrame::Ages() const { return TConstArrayView<float>(Frame.ages(), Count()); }
TConstArrayView<float> FLiberaRendererFrame::Lives() const { return TConstArrayView<float>(Frame.lives(), Count()); }

const float* FLiberaRendererFrame::Read(const TCHAR* id, int32 width) const
{
    LastCount = 0;
    const auto index = Frame.findColumn(FTCHARToUTF8(id).Get());
    if (index < 0 || Frame.columnInfo(static_cast<std::size_t>(index))->width != width)
    {
        auto names = FString{};
        for (auto at = std::size_t{}; at < Frame.columnCount(); ++at)
            names += FString::Printf(TEXT("%s%s (%d)"), at ? TEXT(", ") : TEXT(""), UTF8_TO_TCHAR(Frame.columnInfo(at)->id), int32(Frame.columnInfo(at)->width));
        UE_LOG(LogTemp, Error, TEXT("LIBERA FX: the renderer's card has no output '%s' of %d numbers. It has: %s."), id, width, *names);
        return nullptr;
    }
    LastCount = Count();
    return Frame.columnValues(static_cast<std::size_t>(index));
}

bool FLiberaRenderers::Register(const FString& name, const FString& typeId, FFactory factory)
{
    auto id = FGuid{};
    if (name.IsEmpty() || !factory || !FGuid::ParseExact(typeId, EGuidFormats::DigitsWithHyphens, id))
    {
        UE_LOG(LogTemp, Error, TEXT("LIBERA FX: the renderer '%s' is not registered: it needs the name and the typeId in its card's file, and a function that gives a new object."),
            *name);
        return false;
    }
    auto entry = MakeShared<FLiberaProjectDraw::FEntry>();
    entry->TypeId = id;
    entry->Factory = MoveTemp(factory);
    List().Entries.Add(name, entry);
    ++List().Version;
    return true;
}

bool FLiberaRenderers::Unregister(const FString& name)
{
    if (List().Entries.Remove(name) == 0) return false;
    ++List().Version;
    FLiberaProjectDraw::EndOf(name); // their module may be unloaded next
    return true;
}

TSharedPtr<FLiberaProjectDraw::FEntry> FLiberaProjectDraw::Find(const liberafx::draw::ProjectRenderer& renderer)
{
    const auto* found = List().Entries.Find(ToText(renderer.name));
    return found && (*found)->TypeId == ToGuid(renderer.typeId) ? *found : nullptr;
}

FString FLiberaProjectDraw::Missing(const liberafx::draw::ProjectRenderer& renderer)
{
    const auto name = ToText(renderer.name);
    const auto* found = List().Entries.Find(name);
    return found ? FString::Printf(TEXT("the renderer '%s' is registered with the type id %s, and the effect's card has %s, so its draw is left out."),
            *name, *ToText((*found)->TypeId), *ToText(ToGuid(renderer.typeId)))
        : FString::Printf(TEXT("no renderer '%s' is registered, so its draw is left out."), *name);
}

FLiberaProjectDraw::FLiberaProjectDraw(ULiberaEffectComponent& effect, TSharedRef<const liberafx::draw::Draw> draw, UMaterialInterface* material,
    int32 globalOrder)
    : Effect(&effect), Draw(MoveTemp(draw)), Material(material), GlobalOrder(globalOrder)
{
}

FLiberaProjectDraw::~FLiberaProjectDraw() { End(); }

liberafx::draw::RendererFrame* FLiberaProjectDraw::Frame(liberafx::Result& result)
{
    result = liberafx::Result::Ok;
    if (bCalling) return nullptr; // the code steps its own effect: it still reads the last frame
    const auto draws = Version == List().Version ? Entry : Find(*Draw->project);
    if (!draws || draws->bFailed)
    {
        if (Code) Wait(); // to end it
        else
        {
            Entry = draws;
            Version = List().Version;
        }
        return nullptr;
    }
    if (!Read) result = liberafx::draw::RendererFrame::create(*Draw, Read);
    return Read.get();
}

void FLiberaProjectDraw::Wait()
{
    if (bQueued) return;
    bQueued = true;
    List().Waiting.Add(AsShared());
}

void FLiberaProjectDraw::Hide()
{
    if (!Code || bCalling) return;
    Read->clear();
    Wait();
}

void FLiberaProjectDraw::Leave()
{
    bOver = true;
    if (!bCalling) End(); // else when its code has returned
}

void FLiberaProjectDraw::CallWaiting()
{
    while (!List().Waiting.IsEmpty())
    {
        const auto called = MoveTemp(List().Waiting); // what runs is held here
        List().Waiting.Reset();
        for (const auto& draw : called)
        {
            draw->bQueued = false;
            if (!draw->bCalling) draw->Call();
        }
    }
}

void FLiberaProjectDraw::EndOf(const FString& name)
{
    auto held = TArray<TSharedRef<FLiberaProjectDraw>>{};
    for (auto* draw : List().Drawing)
        if (ToText(draw->Draw->project->name) == name) held.Add(draw->AsShared());
    for (const auto& draw : held)
        if (!draw->bCalling) draw->End();
}

void FLiberaProjectDraw::Call()
{
    bCalling = true;
    if (Version != List().Version)
    {
        Version = List().Version;
        auto found = Find(*Draw->project);
        if (found != Entry) End();
        Entry = MoveTemp(found);
    }
    if (!bOver && Read && Entry && !Entry->bFailed)
    {
        if (!Code) Begin();
        if (Code && !bOver)
        {
            if (auto* parent = Parent.Get(); parent && Read->count() != 0) parent->SetWorldLocation(ToVector(Read->origin()));
            Code->Draw(FLiberaRendererFrame(*Read));
        }
    }
    bCalling = false;
    // Its code may have ended the effect, or unregistered itself.
    if (bOver || !Entry || Entry->bFailed || (Version != List().Version && !Find(*Draw->project))) End();
}

void FLiberaProjectDraw::Begin()
{
    auto* effect = Effect.Get();
    auto* actor = effect ? effect->GetOwner() : nullptr;
    if (!actor || !actor->GetRootComponent()) return;
    const auto entry = Entry; // the factory may register again
    auto code = entry->Factory();
    if (!code)
    {
        entry->bFailed = true;
        UE_LOG(LogTemp, Error, TEXT("LIBERA FX: the factory of the renderer '%s' gives no object, so its draws are left out."), *ToText(Draw->project->name));
        return;
    }
    auto* parent = NewObject<USceneComponent>(actor, NAME_None, RF_Transient);
    parent->SetUsingAbsoluteLocation(true);
    parent->SetUsingAbsoluteRotation(true);
    parent->SetUsingAbsoluteScale(true);
    parent->SetMobility(EComponentMobility::Movable);
    parent->SetupAttachment(actor->GetRootComponent());
    parent->RegisterComponent();
    parent->SetWorldLocation(ToVector(Read->origin()));
    Parent = parent;
    auto setup = FLiberaRendererSetup{};
    setup.Effect = Effect;
    setup.Parent = Parent;
    setup.Material = Material.Get();
    setup.GlobalOrder = GlobalOrder;
    FLiberaRendererValues::Read(*Draw->project, setup);
    Code = MoveTemp(code);
    List().Drawing.Add(this);
    Code->Begin(setup);
}

void FLiberaProjectDraw::End()
{
    if (auto code = MoveTemp(Code))
    {
        List().Drawing.RemoveSingleSwap(this);
        code->End();
    }
    auto* parent = Parent.Get();
    Parent.Reset();
    if (!parent) return;
    auto children = TArray<USceneComponent*>{};
    parent->GetChildrenComponents(true, children);
    for (auto* child : children)
        if (IsValid(child)) child->DestroyComponent();
    parent->DestroyComponent();
}
