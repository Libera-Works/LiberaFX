#include "LibraGpuRibbonDeliveryReader.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include <initializer_list>

namespace LibraGpuPrivate
{
    static bool exactManifestKeys(const TSharedPtr<FJsonObject>& object,
        std::initializer_list<const TCHAR*> keys)
    {
        if (!object || object->Values.Num() != keys.size())
        {
            return false;
        }
        for (const auto key : keys)
        {
            if (!object->HasField(key))
            {
                return false;
            }
        }
        return true;
    }
    static bool manifestText(const TSharedPtr<FJsonObject>& object, const TCHAR* key, const FString& expected)
    {
        auto value = FString{};
        return object && object->TryGetStringField(key, value) && value == expected;
    }
    static bool boundedManifest(const FString& text)
    {
        if (text.IsEmpty() || text.Len() > 65536)
        {
            return false;
        }
        auto depth = 0;
        auto quoted = false;
        auto escaped = false;
        for (const auto c : text)
        {
            if (c == 0)
            {
                return false;
            }
            if (quoted)
            {
                if (escaped)
                {
                    escaped = false;
                }
                else if (c == '\\')
                {
                    escaped = true;
                }
                else if (c == '"')
                {
                    quoted = false;
                }
            }
            else if (c == '"')
            {
                quoted = true;
            }
            else if (c == '{' || c == '[')
            {
                if (++depth > 32)
                {
                    return false;
                }
            }
            else if (c == '}' || c == ']')
            {
                if (--depth < 0)
                {
                    return false;
                }
            }
        }
        return !quoted && depth == 0;
    }
    bool validateRibbonManifest(const FString& json, const FLibraGpuRibbonDelivery& descriptor,
        const FString& deliverySha256, FString& error)
    {
        error.Reset();
        auto root = TSharedPtr<FJsonObject>{};
        if (!boundedManifest(json) ||
            !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(json), root) ||
            !exactManifestKeys(root, {TEXT("version"), TEXT("project"), TEXT("evidence"),
                TEXT("packageSha256"), TEXT("materialContract"), TEXT("systemId"),
                TEXT("rendererId"), TEXT("resources"), TEXT("uses")}))
        {
            error = TEXT("Invalid bounded GPU companion manifest shape.");
            return false;
        }
        const TSharedPtr<FJsonObject>* project = nullptr;
        const TArray<TSharedPtr<FJsonValue>> *resources = nullptr, *uses = nullptr;
        auto version = double{};
        const auto uuid = [](const FGuid& id) { return id.ToString(EGuidFormats::DigitsWithHyphensLower); };
        if (!root->TryGetNumberField(TEXT("version"), version) || version != 1 ||
            !root->TryGetObjectField(TEXT("project"), project) ||
            !exactManifestKeys(*project, {TEXT("engine"), TEXT("projectId")}) ||
            !manifestText(*project, TEXT("engine"), TEXT("Unreal")) ||
            !manifestText(*project, TEXT("projectId"), uuid(descriptor.ProjectId)) ||
            !manifestText(root, TEXT("evidence"), TEXT("caller-supplied-snapshot-not-live")) ||
            !manifestText(root, TEXT("packageSha256"), deliverySha256) ||
            !manifestText(root, TEXT("materialContract"), TEXT("unreal.gpu-unlit-translucent-rgba-uv0-v1")) ||
            !manifestText(root, TEXT("systemId"), uuid(descriptor.SystemId)) ||
            !manifestText(root, TEXT("rendererId"), uuid(descriptor.RendererId)) ||
            !root->TryGetArrayField(TEXT("resources"), resources) || resources->Num() != 1 ||
            !root->TryGetArrayField(TEXT("uses"), uses) || uses->Num() != 1 ||
            (*resources)[0]->Type != EJson::Object || (*uses)[0]->Type != EJson::Object)
        {
            error = TEXT("GPU companion project/content/renderer identity mismatch; it is not independent authority.");
            return false;
        }
        const auto resource = (*resources)[0]->AsObject();
        const auto use = (*uses)[0]->AsObject();
        auto materialNodeText = FString{};
        auto materialNodeId = FGuid{};
        const TSharedPtr<FJsonObject>* binding = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* instances = nullptr;
        if (!exactManifestKeys(resource, {TEXT("id"), TEXT("kind")}) ||
            !manifestText(resource, TEXT("id"), uuid(descriptor.MaterialResourceId)) ||
            !manifestText(resource, TEXT("kind"), TEXT("material")) ||
            !exactManifestKeys(use, {TEXT("nodeId"), TEXT("location"), TEXT("resourceId"),
                TEXT("kind"), TEXT("binding"), TEXT("instancePath")}) ||
            !use->TryGetStringField(TEXT("nodeId"), materialNodeText) ||
            !FGuid::ParseExact(materialNodeText, EGuidFormats::DigitsWithHyphensLower, materialNodeId) ||
            !materialNodeId.IsValid() || materialNodeId == descriptor.SystemId ||
            materialNodeText != uuid(materialNodeId) ||
            !manifestText(use, TEXT("location"), TEXT("material:0")) ||
            !manifestText(use, TEXT("resourceId"), uuid(descriptor.MaterialResourceId)) ||
            !manifestText(use, TEXT("kind"), TEXT("material")) ||
            !use->TryGetArrayField(TEXT("instancePath"), instances) || !instances->IsEmpty() ||
            !use->TryGetObjectField(TEXT("binding"), binding) ||
            !exactManifestKeys(*binding, {TEXT("format"), TEXT("value")}) ||
            !manifestText(*binding, TEXT("format"), TEXT("unreal.object-path")) ||
            !manifestText(*binding, TEXT("value"), descriptor.BindingValue))
        {
            error = TEXT("GPU companion requires the same root material:0 resource/binding as LFGD.");
            return false;
        }
        return true;
    }
}
