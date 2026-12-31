#include "LiberaDebugDrawScope.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/TextRenderComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"

namespace {
// command.world is host world; a text's size is metres, so it gets the units per metre (a model keeps its mesh size).
auto makeTransform(const liberafx::DebugDrawCommand& command, double unitsPerMetre, FTransform& out) -> bool
{
    const auto* m = command.world;
    auto x = FVector(m[0], m[4], m[8]);
    auto y = FVector(m[1], m[5], m[9]);
    auto z = FVector(m[2], m[6], m[10]);
    auto scale = FVector(x.Size(), y.Size(), z.Size());
    if (scale.GetMin() <= SMALL_NUMBER) return false;
    x /= scale.X; y /= scale.Y; z /= scale.Z;
    if (FMath::Abs(FVector::DotProduct(x, y)) > 0.0001 ||
        FMath::Abs(FVector::DotProduct(x, z)) > 0.0001 ||
        FMath::Abs(FVector::DotProduct(y, z)) > 0.0001) return false;
    if (FVector::DotProduct(FVector::CrossProduct(x, y), z) < 0) { x = -x; scale.X = -scale.X; }
    auto rotation = FMatrix::Identity;
    rotation.SetAxes(&x, &y, &z);
    const auto size = command.kind == liberafx::DebugDrawKind::Text ? command.size * unitsPerMetre : double(command.size);
    out = FTransform(FQuat(rotation), FVector(m[3], m[7], m[11]), scale * size);
    return !out.ContainsNaN();
}
}

FLiberaDebugDrawScope::~FLiberaDebugDrawScope() { Clear(); }

void FLiberaDebugDrawScope::Clear()
{
    check(IsInGameThread());
    for (auto& entry : entries)
        if (entry.component.IsValid()) { entry.component->SetVisibility(false); entry.component->DestroyComponent(); }
    entries.Reset();
    queue.reset();
    storage.Reset();
    programSequence = -1;
    readValue = {};
}

bool FLiberaDebugDrawScope::Configure(const std::vector<liberafx::draw::Draw>& draws, AActor& actor,
    FReadValue read, FResolveModel resolve, int64 sequence, FString& error)
{
    Clear(); // A transfer is a new complete scope, not an accumulating draw list.
    // Core checked the debug draws (version, size, text and asset lengths, the five inputs, unique node ids).
    for (const auto& draw : draws)
    {
        if (draw.kind != liberafx::draw::Kind::DebugText && draw.kind != liberafx::draw::Kind::DebugModel) continue;
        auto fail = [&]() { error = TEXT("Invalid preview-only Debug draw descriptor or unavailable input/asset."); Clear(); return false; };
        if (static_cast<SIZE_T>(entries.Num()) >= liberafx::DebugDrawQueue::maximumDraws)
        { error = TEXT("Debug preview scope exceeds 128 draws."); Clear(); return false; }
        auto entry = FEntry{};
        FMemory::Memcpy(entry.command.nodeId, draw.nodeId.data(), 16);
        entry.command.size = static_cast<float>(draw.textSize);
        entry.command.kind = draw.kind == liberafx::draw::Kind::DebugText ? liberafx::DebugDrawKind::Text
            : liberafx::DebugDrawKind::Model;
        // The label text or the model asset path, UTF-8 in the command's fixed buffer.
        const auto isText = entry.command.kind == liberafx::DebugDrawKind::Text;
        const auto& bytes = isText ? draw.text : draw.material;
        if (bytes.size() >= (isText ? sizeof(entry.command.text) : sizeof(entry.command.asset))) return fail();
        FMemory::Memcpy(isText ? entry.command.text : entry.command.asset, bytes.data(), bytes.size());
        const auto converted = FUTF8ToTCHAR(bytes.data(), static_cast<int32>(bytes.size()));
        const auto text = FString(converted.Length(), converted.Get());
        for (const auto& source : draw.inputs)
        {
            auto input = FInput{};
            input.id = FString(UTF8_TO_TCHAR(source.id.c_str()));
            input.width = static_cast<int32>(source.width);
            input.component = static_cast<int32>(source.sourceComponent);
            for (auto lane = 0; lane < input.width; ++lane)
            {
                if (FMath::Abs(source.defaults[lane]) > MAX_flt) return fail();
                input.value[lane] = source.defaults[lane];
            }
            if (source.source)
            {
                if (!read) return fail();
                auto words = std::array<uint32, 4>{};
                for (auto index = 0; index < 16; ++index) words[index / 4] = (words[index / 4] << 8) | (*source.source)[index];
                input.source = FGuid(words[0], words[1], words[2], words[3]);
            }
            entry.inputs.Add(MoveTemp(input));
        }
        auto component = static_cast<USceneComponent*>(nullptr);
        if (entry.command.kind == liberafx::DebugDrawKind::Text)
        {
            auto label = NewObject<UTextRenderComponent>(&actor);
            label->SetText(FText::FromString(text)); // World component, not HUD/screen text.
            label->SetWorldSize(1);
            label->SetHorizontalAlignment(EHTA_Center);
            component = label;
        }
        else
        {
            auto mesh = resolve ? resolve(text) : nullptr;
            if (!mesh) return fail(); // No engine basic-shape substitution.
            auto model = NewObject<UStaticMeshComponent>(&actor);
            model->SetStaticMesh(mesh);
            model->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            component = model;
        }
        component->SetMobility(EComponentMobility::Movable);
        component->SetVisibility(false);
        component->SetAbsolute(true, true, true);
        actor.AddInstanceComponent(component);
        component->RegisterComponent();
        entry.component.Reset(component);
        entries.Add(MoveTemp(entry));
    }
    storage.SetNum(FMath::Max(1, entries.Num()));
    if (queue.initialize(storage.GetData(), static_cast<size_t>(storage.Num())) != liberafx::RenderResult::Ok) return false;
    programSequence = sequence;
    readValue = MoveTemp(read);
    return true;
}

bool FLiberaDebugDrawScope::Update(int64 sequence, const FVector& origin, const liberafx::CoordinateBasis& basis, FString& error)
{
    Basis = basis;
    if (entries.IsEmpty()) return true;
    if (sequence != programSequence) { Clear(); return true; }
    auto fail = [&]() { error = TEXT("Debug world Matrix is non-affine, singular, sheared, nonfinite, or its source is unavailable."); Clear(); return false; };
    queue.reset();
    if (queue.begin() != liberafx::RenderResult::Ok) return fail();
    for (auto& entry : entries)
    {
        auto command = entry.command;
        for (const auto& input : entry.inputs)
        {
            auto value = input.value;
            if (input.source.IsValid())
            {
                auto source = FVector4{};
                auto width = 0;
                if (!readValue || readValue(input.source, source, width) != ELiberaRuntimeResult::Ok ||
                    input.component + input.width > width) return fail();
                for (auto lane = 0; lane < input.width; ++lane) value[lane] = source[input.component + lane];
            }
            if (input.id == TEXT("visible"))
            {
                if (!FMath::IsFinite(value.X)) return fail();
                command.visible = value.X > 0;
            }
            else
            {
                auto row = input.id[3] - TEXT('0');
                for (auto lane = 0; lane < 4; ++lane) command.world[row * 4 + lane] = static_cast<float>(value[lane]);
            }
        }
        // #162: effect space (metres, relative to O) -> the engine world, by conjugation like an engine mesh placement.
        double world[16];
        for (auto lane = 0; lane < 16; ++lane) world[lane] = command.world[lane];
        for (auto row = 0; row < 3; ++row) world[row * 4 + 3] += origin[row];
        if (command.visible && liberafx::convertCoordinates(basis, liberafx::SpatialValueKind::Transform, true, world, 16,
            world) != liberafx::Result::Ok) return fail();
        for (auto lane = 0; lane < 16; ++lane) command.world[lane] = static_cast<float>(world[lane]);
        auto transform = FTransform{};
        if (!liberafx::DebugDrawQueue::valid(command) || (command.visible && !makeTransform(command, basis.unitsPerMetre, transform)) ||
            queue.append(command) != liberafx::RenderResult::Ok) return fail();
    }
    if (queue.seal() != liberafx::RenderResult::Ok) return fail();
    auto accepted = queue.submit([](void* context, liberafx::DebugDrawBatch batch) noexcept
    {
        auto& self = *static_cast<FLiberaDebugDrawScope*>(context);
        // Validate the entire batch before making any component visible.
        if (batch.count != static_cast<size_t>(self.entries.Num())) return false;
        for (auto index = size_t{0}; index < batch.count; ++index)
        {
            auto transform = FTransform{};
            if (!self.entries[static_cast<int32>(index)].component.IsValid() ||
                (batch.commands[index].visible && !makeTransform(batch.commands[index], self.Basis.unitsPerMetre, transform))) return false;
        }
        for (auto index = size_t{0}; index < batch.count; ++index)
        {
            auto transform = FTransform{};
            auto component = self.entries[static_cast<int32>(index)].component.Get();
            if (batch.commands[index].visible)
            {
                makeTransform(batch.commands[index], self.Basis.unitsPerMetre, transform);
                component->SetWorldTransform(transform);
            }
            component->SetVisibility(batch.commands[index].visible);
        }
        return true;
    }, this);
    return accepted == liberafx::RenderResult::Ok ? true : fail();
}
