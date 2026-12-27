#include "LiberaEditorConnectionStatistics.h"

#include "LiberaEffectComponent.h"
#include "Gpu/LiberaGpuDrawBoxes.h"

void FLiberaPreviewStatistics::Read(TConstArrayView<const ULiberaEffectComponent*> effects)
{
    Texts.clear();
    Counters.clear();
    Groups.clear();
    Boxes.clear();
    Reports.clear();
    const auto keep = [this](const FString& text) { return Texts.emplace_back(TCHAR_TO_UTF8(*text)).c_str(); };
    auto counters = TMap<FString, uint64>{};
    auto groups = TArray<FLiberaGroupLimit>{};
    auto limit = uint32{0};
    auto playing = false;
    for (const auto* effect : effects)
    {
        if (!effect) continue;
        if (const auto report = effect->GetPreviewReport(); !report.IsEmpty()) Reports.push_back(keep(report));
        auto effectLimit = uint32{0};
        if (!effect->ReadStatisticsCounters(counters, effectLimit)) continue;
        playing = true;
        limit = FMath::Max(limit, effectLimit);
        effect->ReadGroupLimits(groups);
    }
    for (const auto& counter : counters) Counters.push_back({keep(counter.Key), counter.Value});
    for (const auto& group : groups)
        Groups.push_back({keep(group.Id.ToString(EGuidFormats::DigitsWithHyphensLower)), keep(group.Name),
            static_cast<uint64>(group.Rejected), static_cast<uint64>(group.Limit), group.bMemory ? 1u : 0u, 0u});
    // One log for the target and its copies.
    if (const auto* measured = effects.FindByPredicate([](const auto* effect) { return effect && effect->DrawBoxes; }))
    {
        for (const auto& box : (*measured)->DrawBoxes->Read())
        {
            auto& out = Boxes.emplace_back();
            out.node = keep(box.Key.Node);
            out.renderer = keep(box.Key.Renderer);
            out.camera = box.Key.bCamera ? 1 : 0;
            for (auto axis = 0; axis < 3; ++axis)
            {
                out.minimum[axis] = box.Seen.box.min[axis];
                out.maximum[axis] = box.Seen.box.max[axis];
                out.nearMinimum[axis] = box.Seen.nearCamera.min[axis];
                out.nearMaximum[axis] = box.Seen.nearCamera.max[axis];
            }
        }
    }
    View = {};
    View.structSize = sizeof(View);
    View.playing = playing ? 1 : 0;
    View.signalValuesPerFrame = limit;
    View.counterCount = static_cast<uint32>(Counters.size());
    View.groupCount = static_cast<uint32>(Groups.size());
    View.boxCount = static_cast<uint32>(Boxes.size());
    View.reportCount = static_cast<uint32>(Reports.size());
    View.counters = Counters.data();
    View.groups = Groups.data();
    View.boxes = Boxes.data();
    View.reports = Reports.data();
}
