#include "Samples/LiberaHumanoidTable.h"

#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

bool FLiberaHumanoidTable::Read(const FString& File)
{
    // A .glb: 12 bytes, the length of the text, a word, and the text.
    TArray<uint8> bytes;
    if (!FFileHelper::LoadFileToArray(bytes, *File) || bytes.Num() < 20) return false;
    uint32 size = 0;
    FMemory::Memcpy(&size, bytes.GetData() + 12, sizeof(size));
    if (size > static_cast<uint32>(bytes.Num() - 20)) return false;
    const auto text = FString(StringCast<TCHAR>(reinterpret_cast<const UTF8CHAR*>(bytes.GetData() + 20), size));
    TSharedPtr<FJsonObject> model;
    if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(text), model) || !model) return false;

    const auto place = [](const FJsonObject& owner, const TCHAR* name)
    {
        const auto& at = owner.GetArrayField(name); // Y up in metres, the front is +Z
        return FVector(at[0]->AsNumber(), at[2]->AsNumber(), at[1]->AsNumber()) * 100;
    };
    using FObjects = TArray<TSharedPtr<FJsonValue>>;
    for (const auto& value : model->GetArrayField(TEXT("animations")))
    {
        const auto clip = value->AsObject();
        auto& events = Clips.Add(clip->GetStringField(TEXT("name")));
        const TSharedPtr<FJsonObject>* extras = nullptr;
        if (!clip->TryGetObjectField(TEXT("extras"), extras)) continue;
        const FObjects* list = nullptr;
        if ((*extras)->TryGetArrayField(TEXT("trail"), list))
            for (const auto& cut : *list) events.Trail.Emplace(cut->AsObject()->GetNumberField(TEXT("from")), cut->AsObject()->GetNumberField(TEXT("to")));
        if ((*extras)->TryGetArrayField(TEXT("landings"), list))
            for (const auto& entry : *list)
            {
                const auto landing = entry->AsObject();
                events.Landings.Add({landing->GetNumberField(TEXT("time")), landing->GetStringField(TEXT("foot")) == TEXT("l"),
                    place(*landing, TEXT("place")), landing->GetNumberField(TEXT("size"))});
            }
    }
    const auto scene = model->GetArrayField(TEXT("scenes"))[0]->AsObject()->GetObjectField(TEXT("extras"));
    Hand = FName(scene->GetObjectField(TEXT("blade"))->GetStringField(TEXT("bone")));
    Tip = FName(scene->GetObjectField(TEXT("blade"))->GetStringField(TEXT("tip")));
    const auto show = scene->GetObjectField(TEXT("show"));
    Length = show->GetNumberField(TEXT("length"));
    for (const auto& clip : show->GetArrayField(TEXT("clips")))
        Shown.Add({clip->AsObject()->GetStringField(TEXT("clip")), clip->AsObject()->GetNumberField(TEXT("from")), clip->AsObject()->GetNumberField(TEXT("to"))});
    for (const auto& step : show->GetArrayField(TEXT("way")))
        Way.Emplace(step->AsObject()->GetNumberField(TEXT("time")), step->AsObject()->GetNumberField(TEXT("z")) * 100);
    const auto camera = show->GetObjectField(TEXT("camera"));
    Eye = place(*camera, TEXT("eye"));
    At = place(*camera, TEXT("at"));
    Fov = camera->GetNumberField(TEXT("fov"));
    return true;
}
