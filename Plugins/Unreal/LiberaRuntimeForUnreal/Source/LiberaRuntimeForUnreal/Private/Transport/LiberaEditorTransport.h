#pragma once

#include "CoreMinimal.h"
#include "Templates/UniquePtr.h"

struct FLiberaEditorTransportSettings
{
	FString Host = TEXT("localhost");
	uint16 Port = 8766;
	FString AccessToken;
	FString CertificateFingerprint;
	bool PackagePreview = false;
};

class FLiberaEditorTransport
{
public:
	FLiberaEditorTransport();
	~FLiberaEditorTransport();

	FLiberaEditorTransport(const FLiberaEditorTransport&) = delete;
	FLiberaEditorTransport& operator=(const FLiberaEditorTransport&) = delete;

	bool Start(const FLiberaEditorTransportSettings& Settings, FString& OutError);
	void Stop();
	bool IsConnected() const;
	bool TryReceive(TArray<uint8>& OutMessage);
	void RequestResync();
	bool QueueText(const FString& Message);
	FString GetStatus() const;

private:
	friend class FLiberaEditorTransportQueueTest;
	struct FImpl;
	TUniquePtr<FImpl> Impl;
};
