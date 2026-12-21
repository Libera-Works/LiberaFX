#pragma once

#include "IDetailCustomization.h"

class FLiberaSpawnableAssetDetails final : public IDetailCustomization
{
public:
    static TSharedRef<IDetailCustomization> MakeInstance();
    virtual void CustomizeDetails(IDetailLayoutBuilder& detailBuilder) override;
};
