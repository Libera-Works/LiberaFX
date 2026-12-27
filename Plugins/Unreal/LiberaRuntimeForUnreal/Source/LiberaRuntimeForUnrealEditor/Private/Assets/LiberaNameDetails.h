#pragma once

#include "IPropertyTypeCustomization.h"

// #593: a FLiberaName in a details panel is one text box. What is typed goes in as the whole struct, so that its number is made.
class FLiberaNameDetails final : public IPropertyTypeCustomization
{
public:
    static TSharedRef<IPropertyTypeCustomization> MakeInstance() { return MakeShared<FLiberaNameDetails>(); }
    virtual void CustomizeHeader(TSharedRef<IPropertyHandle> handle, FDetailWidgetRow& row, IPropertyTypeCustomizationUtils& utils) override;
    virtual void CustomizeChildren(TSharedRef<IPropertyHandle>, IDetailChildrenBuilder&, IPropertyTypeCustomizationUtils&) override {}
};
