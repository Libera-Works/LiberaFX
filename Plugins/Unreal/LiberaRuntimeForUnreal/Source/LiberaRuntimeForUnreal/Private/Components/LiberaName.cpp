// #593 (docs/design/names.md): the number of a name, and Blueprint's nodes that take it.
#include "LiberaName.h"

#include "LiberaEffectComponent.h"
#include "UObject/CoreNet.h"
#include "liberafx/engine/Math/LbNameId.h"

#include <string_view>

uint64 FLiberaName::IdOf(const TCHAR* text)
{
    const auto utf8 = FTCHARToUTF8(text);
    return liberafx::NameId(std::string_view(utf8.Get(), static_cast<std::size_t>(utf8.Length()))).value;
}

bool FLiberaName::ImportTextItem(const TCHAR*& buffer, int32 portFlags, UObject* parent, FOutputDevice* errorText)
{
    const auto* rest = StaticStruct()->ImportText(buffer, this, parent, portFlags, errorText, TEXT("LiberaName"), false);
    if (!rest) return false;
    buffer = rest;
    Id = IdOf(*Text);
    return true;
}

void FLiberaName::PostSerialize(const FArchive& archive)
{
    if (archive.IsLoading()) Id = IdOf(*Text);
}

bool FLiberaName::NetSerialize(FArchive& archive, UPackageMap*, bool& success)
{
    archive << Text;
    if (archive.IsLoading()) Id = IdOf(*Text);
    success = !archive.IsError();
    return true;
}

// By the text and its case: whether the text has to be saved.
bool FLiberaName::Identical(const FLiberaName* other, uint32) const
{
    return other && Text.Equals(other->Text, ESearchCase::CaseSensitive);
}

FLiberaName ULiberaNameLibrary::MakeLiberaName(const FString& Text) { return FLiberaName(Text); }

ELiberaRuntimeResult ULiberaNameLibrary::SetPropertyValuesByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, const TArray<double>& Values)
{
    return IsValid(Effect) ? Effect->SetPropertyValues(Name, Values) : ELiberaRuntimeResult::InvalidArgument;
}

ELiberaRuntimeResult ULiberaNameLibrary::SetPropertyFloatByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, double Value)
{
    return IsValid(Effect) ? Effect->SetPropertyFloat(Name, Value) : ELiberaRuntimeResult::InvalidArgument;
}

ELiberaRuntimeResult ULiberaNameLibrary::SetPropertyBoolByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, bool Value)
{
    return IsValid(Effect) ? Effect->SetPropertyBool(Name, Value) : ELiberaRuntimeResult::InvalidArgument;
}

ELiberaRuntimeResult ULiberaNameLibrary::SetPropertyColorByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, FLinearColor Color)
{
    return IsValid(Effect) ? Effect->SetPropertyColor(Name, Color) : ELiberaRuntimeResult::InvalidArgument;
}

ELiberaRuntimeResult ULiberaNameLibrary::SetPropertyLocationByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, FVector Location)
{
    return IsValid(Effect) ? Effect->SetPropertyLocation(Name, Location) : ELiberaRuntimeResult::InvalidArgument;
}

ELiberaRuntimeResult ULiberaNameLibrary::SetPropertyTransformByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, const FTransform& Transform)
{
    return IsValid(Effect) ? Effect->SetPropertyTransform(Name, Transform) : ELiberaRuntimeResult::InvalidArgument;
}

ELiberaRuntimeResult ULiberaNameLibrary::SetPropertySpatialByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, ELiberaSpatialValueKind Kind, const TArray<double>& Values)
{
    return IsValid(Effect) ? Effect->SetPropertySpatial(Name, Kind, Values) : ELiberaRuntimeResult::InvalidArgument;
}

ELiberaRuntimeResult ULiberaNameLibrary::SendSignalByName(ULiberaEffectComponent* Effect, const FLiberaName& Name)
{
    return IsValid(Effect) ? Effect->SendSignal(Name) : ELiberaRuntimeResult::InvalidArgument;
}

ELiberaRuntimeResult ULiberaNameLibrary::SendSignalValuesByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, const TArray<double>& Values)
{
    return IsValid(Effect) ? Effect->SendSignalValues(Name, Values) : ELiberaRuntimeResult::InvalidArgument;
}

ELiberaRuntimeResult ULiberaNameLibrary::SendSignalFloatByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, double Value)
{
    return IsValid(Effect) ? Effect->SendSignalFloat(Name, Value) : ELiberaRuntimeResult::InvalidArgument;
}

ELiberaRuntimeResult ULiberaNameLibrary::SendSignalColorByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, FLinearColor Color)
{
    return IsValid(Effect) ? Effect->SendSignalColor(Name, Color) : ELiberaRuntimeResult::InvalidArgument;
}

ELiberaRuntimeResult ULiberaNameLibrary::SendSignalLocationByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, FVector Location)
{
    return IsValid(Effect) ? Effect->SendSignalLocation(Name, Location) : ELiberaRuntimeResult::InvalidArgument;
}

ELiberaRuntimeResult ULiberaNameLibrary::SendSignalTransformByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, const FTransform& Transform)
{
    return IsValid(Effect) ? Effect->SendSignalTransform(Name, Transform) : ELiberaRuntimeResult::InvalidArgument;
}

ELiberaRuntimeResult ULiberaNameLibrary::SendSignalSpatialByName(ULiberaEffectComponent* Effect, const FLiberaName& Name, ELiberaSpatialValueKind Kind, const TArray<double>& Values)
{
    return IsValid(Effect) ? Effect->SendSignalSpatial(Name, Kind, Values) : ELiberaRuntimeResult::InvalidArgument;
}
