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
};
