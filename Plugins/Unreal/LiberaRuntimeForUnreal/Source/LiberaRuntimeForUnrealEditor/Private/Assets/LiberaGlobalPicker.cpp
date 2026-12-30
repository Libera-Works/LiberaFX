#include "LiberaGlobalPicker.h"

#include "DetailWidgetRow.h"
#include "Dom/JsonObject.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraph/EdGraphSchema.h"
#include "EdGraphSchema_K2.h"
#include "EditorFramework/AssetImportData.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "HAL/FileManager.h"
#include "K2Node_CallFunction.h"
#include "LiberaGlobalGameIo.h"
#include "LiberaProjectAsset.h"
#include "Misc/FileHelper.h"
#include "PropertyHandle.h"
#include "Render/LiberaRenderTargets.h"
#include "SGraphPin.h"
#include "ScopedTransaction.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Styling/AppStyle.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "LiberaGlobalPicker"

static const FName kLbKindMeta(TEXT("LiberaGlobalKind"));

FText FLiberaGlobalEntry::Text() const
{
    const auto kind = Kind == TEXT("inputProperty") ? LOCTEXT("InputProperty", "Input Property")
        : Kind == TEXT("inputSignal") ? LOCTEXT("InputSignal", "Input Signal") : LOCTEXT("OutputSignal", "Output Signal");
    return Type.IsEmpty() ? FText::Format(LOCTEXT("Entry", "{0} ({1})"), FText::FromString(Name), kind)
        : FText::Format(LOCTEXT("EntryWithType", "{0} ({1}, {2})"), FText::FromString(Name), kind, FText::FromString(Type));
}

// ---- The list ----

FLiberaGlobalList& FLiberaGlobalList::Get()
{
    static auto list = FLiberaGlobalList{};
    return list;
}

void FLiberaGlobalList::Refresh(bool now)
{
    const auto time = FPlatformTime::Seconds();
    if (!now && Looked >= 0 && time - Looked < 0.5) return;
    Looked = time;
    // The asset has what a game needs; the names and notes for people are in the file.
    const auto* asset = GetDefault<ULiberaRenderTargetSettings>()->ProjectAsset.LoadSynchronous();
    const auto path = asset && asset->AssetImportData ? asset->AssetImportData->GetFirstFilename() : FString{};
    const auto written = path.IsEmpty() ? FDateTime{} : IFileManager::Get().GetTimeStamp(*path);
    const auto size = path.IsEmpty() ? int64{0} : IFileManager::Get().FileSize(*path);
    if (!now && path == Path && written == Written && size == Size) return;
    Path = path;
    Written = written;
    Size = size;
    Entries.Reset();
    Why = {};
    if (path.IsEmpty())
    {
        Why = LOCTEXT("NoList", "No list of globals. Import project.lfxsettings and choose the asset in Project Settings > Plugins > Libera Render Targets > Project Asset.");
        return;
    }
    auto json = FString{};
    auto root = TSharedPtr<FJsonObject>{};
    if (!FFileHelper::LoadFileToString(json, *path) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(json), root) || !root)
    {
        Why = FText::Format(LOCTEXT("BadList", "The list of globals cannot be read: {0}"), FText::FromString(path));
        return;
    }
    const TArray<TSharedPtr<FJsonValue>>* items = nullptr;
    if (!root->TryGetArrayField(TEXT("globalGameIo"), items)) return; // a project without globals
    for (const auto& item : *items)
    {
        const TSharedPtr<FJsonObject>* fields = nullptr;
        auto entry = FLiberaGlobalEntry{};
        auto id = FString{};
        if (!item->TryGetObject(fields) || !(*fields)->TryGetStringField(TEXT("id"), id) || !FGuid::Parse(id, entry.Id) ||
            !(*fields)->TryGetStringField(TEXT("name"), entry.Name) || !(*fields)->TryGetStringField(TEXT("kind"), entry.Kind))
            continue;
        (void)(*fields)->TryGetStringField(TEXT("type"), entry.Type);
        (void)(*fields)->TryGetStringField(TEXT("note"), entry.Note);
        Entries.Add(MoveTemp(entry));
    }
}

const FLiberaGlobalEntry* FLiberaGlobalList::Find(const FGuid& id) const
{
    return Entries.FindByPredicate([&](const FLiberaGlobalEntry& entry) { return entry.Id == id; });
}

TArray<FLiberaGlobalEntry> FLiberaGlobalList::OfKind(const FString& kind) const
{
    return Entries.FilterByPredicate([&](const FLiberaGlobalEntry& entry) { return kind.IsEmpty() || entry.Kind.Equals(kind, ESearchCase::IgnoreCase); });
}

FText FLiberaGlobalList::Label(const FGuid& id) const
{
    if (!id.IsValid()) return LOCTEXT("None", "None");
    if (const auto* entry = Find(id)) return entry->Text();
    const auto text = FText::FromString(id.ToString(EGuidFormats::DigitsWithHyphensLower));
    return Why.IsEmpty() ? FText::Format(LOCTEXT("Unknown", "Not in the list: {0}"), text) : FText::Format(LOCTEXT("Unread", "No list: {0}"), text);
}

// ---- The widget ----

void SLiberaGlobalPicker::Construct(const FArguments& arguments)
{
    Kind = arguments._Kind;
    Id = arguments._Id;
    OnPicked = arguments._OnPicked;
    ChildSlot
    [
        SNew(SComboButton)
        .OnGetMenuContent(this, &SLiberaGlobalPicker::Menu)
        .ToolTipText_Lambda([this]
        {
            const auto id = Id.Get();
            const auto* entry = id ? FLiberaGlobalList::Get().Find(*id) : nullptr;
            return entry && !entry->Note.IsEmpty() ? FText::FromString(entry->Note) : Label();
        })
        .ButtonContent()
        [
            SNew(STextBlock).Text(this, &SLiberaGlobalPicker::Label).Font(FAppStyle::GetFontStyle(TEXT("PropertyWindow.NormalFont")))
        ]
    ];
}

FText SLiberaGlobalPicker::Label() const
{
    auto& list = FLiberaGlobalList::Get();
    list.Refresh(false);
    const auto id = Id.Get();
    return id ? list.Label(*id) : LOCTEXT("Several", "Multiple Values");
}

TArray<FLiberaGlobalEntry> SLiberaGlobalPicker::Choices() const
{
    FLiberaGlobalList::Get().Refresh(true);
    return FLiberaGlobalList::Get().OfKind(Kind);
}

TSharedRef<SWidget> SLiberaGlobalPicker::Menu()
{
    auto menu = FMenuBuilder(true, nullptr);
    const auto add = [&](const FText& text, const FText& note, const FGuid& id)
    {
        menu.AddMenuEntry(text, note, FSlateIcon(), FUIAction(FExecuteAction::CreateSP(this, &SLiberaGlobalPicker::Pick, id)));
    };
    const auto choices = Choices();
    add(FLiberaGlobalList::Get().Label({}), {}, {});
    for (const auto& entry : choices) add(entry.Text(), FText::FromString(entry.Note), entry.Id);
    if (choices.IsEmpty())
        menu.AddWidget(SNew(STextBlock).AutoWrapText(true).WrapTextAt(400).Text(FLiberaGlobalList::Get().Problem().IsEmpty()
            ? LOCTEXT("Empty", "The list has no such global.") : FLiberaGlobalList::Get().Problem()), {});
    return menu.MakeWidget();
}

// ---- A property ----

void FLiberaGlobalIdDetails::CustomizeHeader(TSharedRef<IPropertyHandle> handle, FDetailWidgetRow& row, IPropertyTypeCustomizationUtils&)
{
    auto kind = FString{};
    for (auto at = TSharedPtr<IPropertyHandle>(handle); at && at->GetProperty() && kind.IsEmpty(); at = at->GetParentHandle())
        kind = at->GetMetaData(kLbKindMeta); // an element has what its array has
    const auto id = handle->GetChildHandle(GET_MEMBER_NAME_CHECKED(FLiberaGlobalId, Id));
    if (!id) return;
    row.NameContent()[handle->CreatePropertyNameWidget()]
    .ValueContent().MinDesiredWidth(250)
    [
        SNew(SLiberaGlobalPicker)
        .Kind(kind)
        .Id_Lambda([id]() -> TOptional<FGuid>
        {
            auto text = FString{};
            auto value = FGuid{};
            return id->GetValueAsFormattedString(text) == FPropertyAccess::Success && FGuid::Parse(text, value) ? value : TOptional<FGuid>{};
        })
        .OnPicked_Lambda([id](const FGuid& picked) { (void)id->SetValueFromFormattedString(picked.ToString()); })
    ];
}

// ---- A Blueprint pin ----

class SLiberaGlobalPin final : public SGraphPin
{
public:
    SLATE_BEGIN_ARGS(SLiberaGlobalPin) {}
    SLATE_END_ARGS()

    void Construct(const FArguments&, UEdGraphPin* pin) { SGraphPin::Construct(SGraphPin::FArguments(), pin); }

protected:
    virtual TSharedRef<SWidget> GetDefaultValueWidget() override
    {
        return SNew(SLiberaGlobalPicker)
            .Visibility(this, &SGraphPin::GetDefaultValueVisibility)
            .Kind(KindOf(*GraphPinObj))
            .Id_Lambda([this]() -> TOptional<FGuid>
            {
                auto id = FGuid{};
                auto text = FString{};
                if (GraphPinObj->GetDefaultAsString().Split(TEXT("Id="), nullptr, &text)) (void)FGuid::Parse(text.Left(32), id);
                return id;
            })
            .OnPicked(this, &SLiberaGlobalPin::Set);
    }

private:
    static FString KindOf(const UEdGraphPin& pin)
    {
        const auto* call = Cast<UK2Node_CallFunction>(pin.GetOwningNodeUnchecked());
        const auto* function = call ? call->GetTargetFunction() : nullptr;
        if (!function) return {};
        const auto* parameter = function->FindPropertyByName(pin.PinName);
        return parameter && parameter->HasMetaData(kLbKindMeta) ? parameter->GetMetaData(kLbKindMeta) : function->GetMetaData(kLbKindMeta);
    }

    void Set(const FGuid& id)
    {
        const auto text = id.IsValid() ? FString::Printf(TEXT("(Id=%s)"), *id.ToString()) : FString{};
        if (GraphPinObj->GetDefaultAsString() == text) return;
        const auto transaction = FScopedTransaction(LOCTEXT("Pick", "Choose a Global"));
        GraphPinObj->Modify();
        GraphPinObj->GetSchema()->TrySetDefaultValue(*GraphPinObj, text);
    }
};

TSharedPtr<SGraphPin> FLiberaGlobalPinFactory::CreatePin(UEdGraphPin* pin) const
{
    const auto* type = Cast<UScriptStruct>(pin->PinType.PinSubCategoryObject.Get());
    if (pin->PinType.PinCategory != UEdGraphSchema_K2::PC_Struct || pin->PinType.IsContainer() || !type ||
        type->GetFName() != TEXT("LiberaGlobalId"))
        return nullptr;
    return SNew(SLiberaGlobalPin, pin);
}

#undef LOCTEXT_NAMESPACE
