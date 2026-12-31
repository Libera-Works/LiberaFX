#pragma once

#include "IDetailCustomization.h"
#include "LiberaRuntimeTypes.h"

class IPropertyHandle;

// #424: the Input Properties of the component's effect, each with an editor of its type and the package's Initial value as the
// value to reset to. Initial Properties keeps only what the component changes.
class LIBERARUNTIMEFORUNREALEDITOR_API FLiberaEffectComponentDetails final : public IDetailCustomization
{
public:
    static TSharedRef<IDetailCustomization> MakeInstance();
    virtual void CustomizeDetails(IDetailLayoutBuilder& builder) override;

    // The value of the selected components, or that of the package; unset: they do not have the same.
    static TOptional<TArray<double>> Read(const TSharedRef<IPropertyHandle>& list, const FLiberaGameIoPort& port);
    // Gives it to every selected component; the package's own value: back to the package.
    static void Store(const TSharedRef<IPropertyHandle>& list, const FLiberaGameIoPort& port, const TArray<double>& values);
};
