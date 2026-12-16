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
    auto read = false;
    for (const auto* effect : Effects)
    {
        auto effectLimit = uint32{0};
        if (effect && effect->ReadStatisticsCounters(counters, effectLimit))
        {
            read = true;
            limit = FMath::Max(limit, effectLimit);
        }
    }
    if (!read) return false;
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
    writer->WriteObjectEnd();
    writer->Close();
    return true;
}
