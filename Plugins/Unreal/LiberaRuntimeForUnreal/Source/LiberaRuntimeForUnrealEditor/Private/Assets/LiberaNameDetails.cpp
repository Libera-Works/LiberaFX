#include "LiberaNameDetails.h"

#include "DetailWidgetRow.h"
#include "LiberaName.h"
#include "PropertyHandle.h"
#include "Widgets/Input/SEditableTextBox.h"

#define LOCTEXT_NAMESPACE "LiberaNameDetails"

void FLiberaNameDetails::CustomizeHeader(TSharedRef<IPropertyHandle> handle, FDetailWidgetRow& row, IPropertyTypeCustomizationUtils& utils)
{
    row.NameContent()[handle->CreatePropertyNameWidget()]
    .ValueContent().MinDesiredWidth(250)
    [
        SNew(SEditableTextBox)
        .Font(utils.GetRegularFont())
        .IsEnabled_Lambda([handle] { return !handle->IsEditConst(); })
        .Text_Lambda([handle]
        {
            const FLiberaName* first = nullptr;
            auto same = true;
            handle->EnumerateConstRawData([&](const void* data, int32, int32)
            {
                const auto* name = static_cast<const FLiberaName*>(data);
                if (first && name && !name->Identical(first, 0)) same = false;
                if (!first) first = name;
                return same;
            });
            return !same ? LOCTEXT("Several", "Multiple Values") : first ? FText::FromString(first->GetText()) : FText::GetEmpty();
        })
        .OnTextCommitted_Lambda([handle](const FText& text, ETextCommit::Type)
        {
            const auto name = FLiberaName(text.ToString());
            auto changed = false;
            handle->EnumerateConstRawData([&](const void* data, int32, int32)
            {
                changed |= data && !static_cast<const FLiberaName*>(data)->Identical(&name, 0);
                return !changed;
            });
            if (!changed) return;
            auto value = FString{};
            FLiberaName::StaticStruct()->ExportText(value, &name, nullptr, nullptr, PPF_None, nullptr);
            (void)handle->SetValueFromFormattedString(value);
        })
    ];
}

#undef LOCTEXT_NAMESPACE
