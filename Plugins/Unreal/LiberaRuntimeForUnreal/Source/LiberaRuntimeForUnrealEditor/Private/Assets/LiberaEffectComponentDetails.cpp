#include "LiberaEffectComponentDetails.h"

#include "Components/LiberaEffectComponent.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Engine/World.h"
#include "IPropertyUtilities.h"
#include "PropertyHandle.h"
#include "Render/LiberaPostProcess.h"
#include "ScopedTransaction.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Colors/SColorPicker.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "liberafx/engine/Renderer/LbPostProcess.h"

#define LOCTEXT_NAMESPACE "LiberaEffectComponentDetails"

namespace LiberaEffectComponentDetailsPrivate
{
// The list of each selected component.
static auto Lists(const TSharedRef<IPropertyHandle>& list) -> TArray<TArray<FLiberaInitialProperty>*>
{
    auto raw = TArray<void*>{};
    list->AccessRawData(raw);
    auto lists = TArray<TArray<FLiberaInitialProperty>*>{};
    for (auto* item : raw)
        if (item) lists.Add(static_cast<TArray<FLiberaInitialProperty>*>(item));
    return lists;
}

static auto IsOf(const FString& name)
{
    return [&name](const FLiberaInitialProperty& item) { return item.Name.Equals(name, ESearchCase::CaseSensitive); };
}

static auto ColorOf(const TOptional<TArray<double>>& values) -> FLinearColor
{
    return values ? FLinearColor(static_cast<float>((*values)[0]), static_cast<float>((*values)[1]), static_cast<float>((*values)[2]),
        static_cast<float>((*values)[3])) : FLinearColor::Transparent;
}

static auto Editor(const TSharedRef<IPropertyHandle>& list, const FLiberaGameIoPort& port) -> TSharedRef<SWidget>
{
    using FDetails = FLiberaEffectComponentDetails;
    if (port.bIsBool)
        return SNew(SCheckBox)
            .IsChecked_Lambda([list, port] {
                const auto values = FDetails::Read(list, port);
                return !values ? ECheckBoxState::Undetermined : (*values)[0] != 0 ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
            })
            .OnCheckStateChanged_Lambda([list, port](ECheckBoxState state) { FDetails::Store(list, port, {state == ECheckBoxState::Checked ? 1.0 : 0.0}); });
    if (port.bIsColor)
        return SNew(SColorBlock)
            .Color_Lambda([list, port] { return ColorOf(FDetails::Read(list, port)); })
            .AlphaDisplayMode(EColorBlockAlphaDisplayMode::Separate)
            .Size(FVector2D(120, 18))
            .OnMouseButtonDown_Lambda([list, port](const FGeometry&, const FPointerEvent& mouse) {
                if (mouse.GetEffectingButton() != EKeys::LeftMouseButton) return FReply::Unhandled();
                auto picker = FColorPickerArgs{};
                picker.bUseAlpha = true;
                picker.bOnlyRefreshOnMouseUp = true;
                picker.InitialColor = ColorOf(FDetails::Read(list, port));
                picker.OnColorCommitted = FOnLinearColorValueChanged::CreateLambda([list, port](FLinearColor color) {
                    if (list->IsValidHandle()) FDetails::Store(list, port, {color.R, color.G, color.B, color.A});
                });
                OpenColorPicker(picker);
                return FReply::Handled();
            });
    auto box = SNew(SHorizontalBox);
    for (auto lane = 0; lane < port.InitialValues.Num(); ++lane)
        box->AddSlot().Padding(0, 0, 4, 0)
        [
            SNew(SNumericEntryBox<double>)
            .Font(IDetailLayoutBuilder::GetDetailFont())
            .UndeterminedString(LOCTEXT("Several", "Multiple Values"))
            .Value_Lambda([list, port, lane] {
                const auto values = FDetails::Read(list, port);
                return values ? TOptional<double>((*values)[lane]) : TOptional<double>{};
            })
            .OnValueCommitted_Lambda([list, port, lane](double value, ETextCommit::Type) {
                const auto values = FDetails::Read(list, port);
                if (values && (*values)[lane] == value) return; // the box lost the focus
                auto edited = values.Get(port.InitialValues);
                edited[lane] = value;
                FDetails::Store(list, port, edited);
            })
        ];
    return box;
}

// #526: the effect gives values to the screen, and its world has nothing that shows them.
static auto MissesController(const ULiberaEffectComponent& effect, const TArray<FLiberaGameIoPort>& ports) -> bool
{
    const auto* world = effect.GetWorld();
    const auto* screen = world ? world->GetSubsystem<ULiberaPostProcessSubsystem>() : nullptr;
    return screen && !screen->GetController() &&
        ports.ContainsByPredicate([](const auto& port) { return liberafx::post_process::propertyIndex(TCHAR_TO_UTF8(*port.Name)) >= 0; });
}

static auto Text(const FLiberaGameIoPort& port) -> FText
{
    if (port.bIsBool) return port.InitialValues[0] != 0 ? LOCTEXT("On", "on") : LOCTEXT("Off", "off");
    return FText::FromString(FString::JoinBy(port.InitialValues, TEXT(", "), [](double value) { return FString::SanitizeFloat(value, 0); }));
}
} // namespace LiberaEffectComponentDetailsPrivate

TSharedRef<IDetailCustomization> FLiberaEffectComponentDetails::MakeInstance()
{
    return MakeShared<FLiberaEffectComponentDetails>();
}

TOptional<TArray<double>> FLiberaEffectComponentDetails::Read(const TSharedRef<IPropertyHandle>& list, const FLiberaGameIoPort& port)
{
    using namespace LiberaEffectComponentDetailsPrivate;
    auto found = TOptional<TArray<double>>{};
    for (const auto* own : Lists(list))
    {
        const auto* item = own->FindByPredicate(IsOf(port.Name));
        const auto& values = item && item->Values.Num() == port.InitialValues.Num() ? item->Values : port.InitialValues; // else of another package
        if (found && *found != values) return {};
        found = values;
    }
    return found;
}

void FLiberaEffectComponentDetails::Store(const TSharedRef<IPropertyHandle>& list, const FLiberaGameIoPort& port, const TArray<double>& values)
{
    using namespace LiberaEffectComponentDetailsPrivate;
    const auto* property = list->GetProperty();
    if (!property) return;
    // As text through the handle: it undoes, marks the package and reaches the instances of a Blueprint's component.
    auto texts = TArray<FString>{};
    for (const auto* own : Lists(list))
    {
        auto edited = *own;
        edited.RemoveAll(IsOf(port.Name));
        if (values != port.InitialValues)
        {
            auto& item = edited.AddDefaulted_GetRef();
            item.Name = port.Name;
            item.Values = values;
        }
        property->ExportTextItem_Direct(texts.AddDefaulted_GetRef(), &edited, nullptr, nullptr, PPF_None);
    }
    const auto transaction = FScopedTransaction(FText::Format(LOCTEXT("Set", "Set {0}"), FText::FromString(port.Name)));
    list->SetPerObjectValues(texts);
}

void FLiberaEffectComponentDetails::CustomizeDetails(IDetailLayoutBuilder& builder)
{
    using namespace LiberaEffectComponentDetailsPrivate;
    const auto list = builder.GetProperty(GET_MEMBER_NAME_CHECKED(ULiberaEffectComponent, InitialProperties));
    const auto package = builder.GetProperty(GET_MEMBER_NAME_CHECKED(ULiberaEffectComponent, Package));
    package->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda([utilities = TWeakPtr<IPropertyUtilities>(builder.GetPropertyUtilities())] {
        if (const auto pinned = utilities.Pin()) pinned->RequestForceRefresh();
    }));
    builder.HideProperty(list);
    // Selected components that play different packages have no list in common.
    auto objects = TArray<TWeakObjectPtr<UObject>>{};
    builder.GetObjectsBeingCustomized(objects);
    const auto* first = objects.IsEmpty() ? nullptr : Cast<ULiberaEffectComponent>(objects[0].Get());
    if (!first) return;
    for (const auto& object : objects)
        if (const auto* other = Cast<ULiberaEffectComponent>(object.Get()); !other || other->Package != first->Package) return;
    const auto ports = first->GetGameIoPorts();
    if (MissesController(*first, ports))
        builder.EditCategory("LiberaInputProperties", LOCTEXT("Category", "Libera Input Properties"), ECategoryPriority::Important)
            .AddCustomRow(LOCTEXT("Controller", "LIBERA Post Process Controller"))
            .WholeRowContent()
            [
                SNew(STextBlock).AutoWrapText(true).Font(IDetailLayoutBuilder::GetDetailFont()).ColorAndOpacity(FLinearColor(1, .6f, .1f))
                .Text(LOCTEXT("NoController", "This effect changes the screen, but the level has no Controller for it, so nothing is seen of that. "
                    "Place the actor LIBERA Post Process Controller in the level."))
            ];
    for (const auto& port : ports)
    {
        if (port.InitialValues.IsEmpty()) continue;
        const auto name = FText::FromString(port.Name);
        builder.EditCategory("LiberaInputProperties", LOCTEXT("Category", "Libera Input Properties"), ECategoryPriority::Important)
            .AddCustomRow(name)
            .NameContent()
            [
                SNew(STextBlock).Text(name).Font(IDetailLayoutBuilder::GetDetailFont())
                .ToolTipText(FText::Format(LOCTEXT("Help", "What the effect starts with, until the game sets a value. Its Initial value is {0}."), Text(port)))
            ]
            .ValueContent().MinDesiredWidth(port.InitialValues.Num() > 1 && !port.bIsColor ? 250.f : 125.f)
            [
                Editor(list, port)
            ]
            .OverrideResetToDefault(FResetToDefaultOverride::Create(
                TAttribute<bool>::CreateLambda([list, port] { return Read(list, port) != TOptional<TArray<double>>(port.InitialValues); }),
                FSimpleDelegate::CreateLambda([list, port] { Store(list, port, port.InitialValues); })));
    }
}

#undef LOCTEXT_NAMESPACE
