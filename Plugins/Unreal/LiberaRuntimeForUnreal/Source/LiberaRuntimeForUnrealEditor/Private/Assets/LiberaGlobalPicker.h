#pragma once

#include "CoreMinimal.h"
#include "EdGraphUtilities.h"
#include "IPropertyTypeCustomization.h"
#include "Widgets/SCompoundWidget.h"

// #290 (docs/design/game-api.md §9.3): choose a global of the project by its name, in the details of a property of the type
// FLiberaGlobalId and on a Blueprint pin of that type. The names come from the project.lfxsettings
// that the settings' Project Asset was imported from (Libera Render Targets); what is stored is the id alone, so a rename changes nothing in the game.
// Only some kinds: meta = (LiberaGlobalKind = "InputProperty"), "InputSignal" or "OutputSignal", on the property, the
// function's parameter or the function.
struct FLiberaGlobalEntry
{
    FGuid Id;
    FString Name, Kind, Type, Note;
    FText Text() const; // "Wind (Input Property, Vector3)"
};

// The list as the file has it now: it is looked at again while a picker is on the screen.
class LIBERARUNTIMEFORUNREALEDITOR_API FLiberaGlobalList
{
public:
    static FLiberaGlobalList& Get();
    void Refresh(bool now); // now: read the file; else at most twice a second, and only when it changed
    const FLiberaGlobalEntry* Find(const FGuid& id) const;
    TArray<FLiberaGlobalEntry> OfKind(const FString& kind) const; // empty kind: all
    FText Label(const FGuid& id) const; // an id that the list does not have is shown as such
    const FText& Problem() const { return Why; } // empty: there is a list

private:
    TArray<FLiberaGlobalEntry> Entries;
    FText Why;
    FString Path;
    FDateTime Written;
    int64 Size = -1;
    double Looked = -1;
};

DECLARE_DELEGATE_OneParam(FOnLiberaGlobalPicked, const FGuid&);

class LIBERARUNTIMEFORUNREALEDITOR_API SLiberaGlobalPicker final : public SCompoundWidget
{
public:
    SLATE_BEGIN_ARGS(SLiberaGlobalPicker) {}
        SLATE_ARGUMENT(FString, Kind)
        SLATE_ATTRIBUTE(TOptional<FGuid>, Id) // unset: several objects with different ids
        SLATE_EVENT(FOnLiberaGlobalPicked, OnPicked)
    SLATE_END_ARGS()

    void Construct(const FArguments& arguments);
    FText Label() const;
    TArray<FLiberaGlobalEntry> Choices() const; // reads the file again
    TSharedRef<SWidget> Menu();
    void Pick(FGuid id) { (void)OnPicked.ExecuteIfBound(id); } // not valid: none

private:
    FString Kind;
    TAttribute<TOptional<FGuid>> Id;
    FOnLiberaGlobalPicked OnPicked;
};

class FLiberaGlobalIdDetails final : public IPropertyTypeCustomization
{
public:
    static TSharedRef<IPropertyTypeCustomization> MakeInstance() { return MakeShared<FLiberaGlobalIdDetails>(); }
    virtual void CustomizeHeader(TSharedRef<IPropertyHandle> handle, FDetailWidgetRow& row, IPropertyTypeCustomizationUtils& utils) override;
    virtual void CustomizeChildren(TSharedRef<IPropertyHandle>, IDetailChildrenBuilder&, IPropertyTypeCustomizationUtils&) override {}
};

struct FLiberaGlobalPinFactory final : public FGraphPanelPinFactory
{
    virtual TSharedPtr<SGraphPin> CreatePin(UEdGraphPin* pin) const override;
};
