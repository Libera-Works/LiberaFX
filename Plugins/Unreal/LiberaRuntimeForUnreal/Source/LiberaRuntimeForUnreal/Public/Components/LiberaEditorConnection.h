#pragma once

#include "LiberaEditorConnectionComponent.h"

/// The border to the module LiberaLivePreview, which talks with the LIBERA FX editor. Shipping builds do not contain that module;
/// ULiberaEditorConnectionComponent is here, because levels may contain it, and without the module it says that there is no live preview.
struct ILiberaEditorConnection
{
    virtual ~ILiberaEditorConnection() = default;
    // False: the connection is over, and the component's Status says why.
    virtual bool Connect(const FString& invitation) = 0;
    virtual bool Find(const FString& testPipe) = 0;
    virtual bool Select(const FString& pipeName) = 0;
    virtual auto GetFoundEditors() const -> TArray<ULiberaEditorConnectionComponent::FFoundEditor> = 0;
    virtual bool IsSearching() const = 0;
    virtual void RequestPackage() = 0;
    virtual void Tick() = 0;
    virtual bool QueueMessage(const FString& message) = 0;
    virtual void End(bool restoreEffect) = 0;
#if WITH_DEV_AUTOMATION_TESTS
    virtual bool ConnectForTest() = 0;
    virtual bool ApplyMessageForTest(TConstArrayView<uint8> message) = 0;
    virtual int32 InstanceCountForTest() const = 0;
    virtual ULiberaEffectComponent* InstanceForTest(int32 index) const = 0;
#endif
};

/// Null when it could not start.
using FMakeLiberaEditorConnection = TSharedPtr<ILiberaEditorConnection, ESPMode::NotThreadSafe> (*)(ULiberaEditorConnectionComponent& owner);
/// The module says how a connection is made when it is loaded, and null when it goes. Game thread.
LIBERARUNTIMEFORUNREAL_API void SetLiberaEditorConnectionMaker(FMakeLiberaEditorConnection make);
