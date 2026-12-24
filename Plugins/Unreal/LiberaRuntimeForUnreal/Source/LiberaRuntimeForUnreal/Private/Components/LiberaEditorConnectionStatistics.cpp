#include "LiberaEditorConnectionStatistics.h"

#include "LiberaEffectComponent.h"
#include "Dom/JsonObject.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

bool LiberaBuildPreviewStatistics(TConstArrayView<const ULiberaEffectComponent*> Effects, int64 ProgramSequence, FString& Out)
{
    auto counters = TMap<FString, uint64>{};
    auto limit = uint32{0};
    auto groups = TArray<FLiberaGroupLimit>{};
    auto read = false;
    auto reports = TArray<FString>{};
    for (const auto* effect : Effects)
    {
        auto effectLimit = uint32{0};
        if (auto report = effect ? effect->GetPreviewReport() : FString{}; !report.IsEmpty() && report != TEXT("{\"signals\":[]}") && reports.Num() < 64)
            reports.Add(MoveTemp(report));
        if (effect && effect->ReadStatisticsCounters(counters, effectLimit))
        {
            read = true;
            limit = FMath::Max(limit, effectLimit);
            effect->ReadGroupLimits(groups);
        }
    }
    if (!read && reports.IsEmpty()) return false;
    counters.KeySort(TLess<FString>());
    Out.Reset();
    auto writer = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Out);
    writer->WriteObjectStart();
    writer->WriteValue(TEXT("type"), TEXT("statistics"));
    writer->WriteValue(TEXT("programSequence"), ProgramSequence);
    writer->WriteObjectStart(TEXT("counters"));
    for (const auto& counter : counters)
    {
        if (counter.Value == 0) continue; // only what happened; an absent counter is 0
        // Every counter as an exact integer (the JSON writer would print large values as doubles).
        writer->WriteRawJSONValue(counter.Key, LexToString(counter.Value));
    }
    writer->WriteObjectEnd();
    writer->WriteObjectStart(TEXT("limits"));
    writer->WriteRawJSONValue(TEXT("signalValuesPerFrame"), LexToString(limit));
    writer->WriteObjectEnd();
    if (!groups.IsEmpty()) // #376
    {
        writer->WriteArrayStart(TEXT("groups"));
        for (auto index = 0; index < FMath::Min(groups.Num(), 32); ++index)
        {
            writer->WriteObjectStart();
            writer->WriteValue(TEXT("id"), groups[index].Id.ToString(EGuidFormats::DigitsWithHyphensLower));
            writer->WriteValue(TEXT("name"), groups[index].Name);
            writer->WriteRawJSONValue(TEXT("rejected"), LexToString(groups[index].Rejected));
            writer->WriteRawJSONValue(TEXT("limit"), LexToString(groups[index].Limit));
            writer->WriteValue(TEXT("memory"), groups[index].bMemory);
            writer->WriteObjectEnd();
        }
        writer->WriteArrayEnd();
    }
    if (!reports.IsEmpty()) writer->WriteRawJSONValue(TEXT("effects"), TEXT("[") + FString::Join(reports, TEXT(",")) + TEXT("]"));
    writer->WriteObjectEnd();
    writer->Close();
    return true;
}
