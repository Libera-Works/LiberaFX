#include "LibraGpuRibbonDeliveryReader.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include <initializer_list>

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace LibraGpuPrivate
{
    static uint32 diagnosticWord(const TArray<uint8>& bytes, int32 offset)
    {
        return uint32(bytes[offset]) | uint32(bytes[offset + 1]) << 8 |
            uint32(bytes[offset + 2]) << 16 | uint32(bytes[offset + 3]) << 24;
    }

    FString hashRibbonBytes(const TArray<uint8>& bytes)
    {
        uint8 digest[SHA256_DIGEST_LENGTH];
        SHA256(bytes.GetData(), bytes.Num(), digest);
        return BytesToHex(digest, UE_ARRAY_COUNT(digest)).ToLower();
    }

    static bool decodeRibbonTypedPackage(const TArray<uint8>& bytes, FString& json, FString& error, uint32 version)
    {
        json.Reset();
        if (bytes.Num() < 29 || bytes.Num() > 16 * 1024 * 1024 ||
            bytes[0] != 'L' || bytes[1] != 'F' || bytes[2] != 'X' || bytes[3] != 'P' ||
            diagnosticWord(bytes, 4) != (24u << 16 | version) ||
            (uint64(diagnosticWord(bytes, 8)) | uint64(diagnosticWord(bytes, 12)) << 32) != uint64(bytes.Num()) ||
            diagnosticWord(bytes, 16) != 1 || diagnosticWord(bytes, 20) != 0 ||
            diagnosticWord(bytes, 24) != uint32(bytes.Num() - 28))
        {
            error = FString::Printf(TEXT("Expected GPU .lfxp v%u/schema1; other package purposes and renamed LFGD are rejected."), version);
            return false;
        }
        const auto count = bytes.Num() - 28;
        const auto decoded = FUTF8ToTCHAR(reinterpret_cast<const ANSICHAR*>(bytes.GetData() + 28), count);
        const auto encoded = FTCHARToUTF8(decoded.Get(), decoded.Length());
        if (encoded.Length() != count || FMemory::Memcmp(encoded.Get(), bytes.GetData() + 28, count) != 0)
        {
            error = TEXT("GPU diagnostic JSON must be exact UTF-8.");
            return false;
        }
        json = FString(decoded.Length(), decoded.Get());
        for (const auto c : json)
        {
            if (!c)
            {
                json.Reset();
                error = TEXT("GPU diagnostic JSON cannot contain raw NUL.");
                return false;
            }
        }
        return true;
    }

    bool decodeRibbonDiagnosticPackage(const TArray<uint8>& bytes, FString& json, FString& error)
    {
        const auto cross = bytes.Num() >= 6 && bytes[4] == 10 && bytes[5] == 0;
        const auto profile = bytes.Num() >= 6 && bytes[4] == 12 && bytes[5] == 0;
        const auto trail = bytes.Num() >= 6 && bytes[4] == 14 && bytes[5] == 0;
        return decodeRibbonTypedPackage(bytes, json, error, trail ? 14 : profile ? 12 : cross ? 10 : 8);
    }

    bool decodeRibbonCookedPackage(const TArray<uint8>& bytes, FString& json, FString& error)
    {
        const auto cross = bytes.Num() >= 6 && bytes[4] == 11 && bytes[5] == 0;
        const auto profile = bytes.Num() >= 6 && bytes[4] == 13 && bytes[5] == 0;
        const auto trail = bytes.Num() >= 6 && bytes[4] == 15 && bytes[5] == 0;
        return decodeRibbonTypedPackage(bytes, json, error, trail ? 15 : profile ? 13 : cross ? 11 : 9);
    }

    static bool diagnosticKeys(const TSharedPtr<FJsonObject>& object,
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

    static bool diagnosticText(const TSharedPtr<FJsonObject>& object, const TCHAR* key, const FString& expected)
    {
        auto value = FString{};
        return object->TryGetStringField(key, value) && value == expected;
    }

    bool validateRibbonDiagnosticManifest(const FString& json, const FLibraGpuRibbonDelivery& descriptor,
        const FString& packageSha256, FString& error)
    {
        auto quoted = false;
        auto escaped = false;
        auto depth = 0;
        if (!descriptor.bDiagnosticOnly || json.IsEmpty() || json.Len() > 65536)
        {
            error = TEXT("Missing bounded GPU diagnostic companion.");
            return false;
        }
        const auto utf8 = FTCHARToUTF8(*json, json.Len());
        if (utf8.Length() > 65536)
        {
            error = TEXT("GPU diagnostic companion exceeds 65536 UTF-8 bytes.");
            return false;
        }
        for (const auto c : json)
        {
            if (!c)
            {
                error = TEXT("Raw NUL in GPU diagnostic companion.");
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
                    error = TEXT("GPU diagnostic companion nesting exceeds its limit.");
                    return false;
                }
            }
            else if (c == '}' || c == ']')
            {
                if (--depth < 0)
                {
                    error = TEXT("Unbalanced GPU diagnostic companion.");
                    return false;
                }
            }
        }
        auto root = TSharedPtr<FJsonObject>{};
        const TSharedPtr<FJsonObject>* project = nullptr;
        auto version = double{};
        if (quoted || depth || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(json), root) ||
            !diagnosticKeys(root, {TEXT("version"), TEXT("project"), TEXT("evidence"), TEXT("packageSha256"),
                TEXT("diagnosticContract"), TEXT("systemId"), TEXT("rendererId")}) ||
            !root->TryGetNumberField(TEXT("version"), version) || version != 1 ||
            !root->TryGetObjectField(TEXT("project"), project) ||
            !diagnosticKeys(*project, {TEXT("engine"), TEXT("projectId")}) ||
            !diagnosticText(*project, TEXT("engine"), TEXT("Unreal")) ||
            !diagnosticText(*project, TEXT("projectId"), descriptor.ProjectId.ToString(EGuidFormats::DigitsWithHyphensLower)) ||
            !diagnosticText(root, TEXT("systemId"), descriptor.SystemId.ToString(EGuidFormats::DigitsWithHyphensLower)) ||
            !diagnosticText(root, TEXT("rendererId"), descriptor.RendererId.ToString(EGuidFormats::DigitsWithHyphensLower)) ||
            !diagnosticText(root, TEXT("packageSha256"), packageSha256) ||
            !diagnosticText(root, TEXT("evidence"), TEXT("caller-supplied-snapshot-not-live")) ||
            !diagnosticText(root, TEXT("diagnosticContract"), TEXT("unreal.gpu-pie-vertex-rgba-preview-v1")))
        {
            error = TEXT("GPU diagnostic companion/whole package SHA/identity does not match; this is not material approval.");
            return false;
        }
        return true;
    }
}
