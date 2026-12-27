#pragma once

#include "CoreMinimal.h"
#include "Templates/UniquePtr.h"

#include "liberafx/LivePreview.h"

/// One WebSocket with TLS for the live preview library (liberafx/LivePreview.h), on a thread of its own. The library checks the
/// certificate, and gets what is received. Only the destructor waits for the thread, at most about a second.
class FLiberaEditorTransport final
{
public:
	static constexpr uint64 MaximumMessage = 128ull * 1024ull * 1024ull + 48ull;

	FLiberaEditorTransport(LiberaLivePreviewHandle preview, uint64 socket);
	~FLiberaEditorTransport();
	FLiberaEditorTransport(const FLiberaEditorTransport&) = delete;
	FLiberaEditorTransport& operator=(const FLiberaEditorTransport&) = delete;

	/// Goes on in the background; the library hears how it ends. False: this address or platform cannot.
	bool Open(const FString& host, uint32 port, const char* path);
	void Close();
	/// The thread has ended: the destructor does not wait.
	bool IsOver() const;
	uint64 GetSocket() const;
	/// Whether an answer of this size may go out now. The library's own small messages have some more room.
	bool HasRoom(int32 bytes) const;
	bool Send(const char* text, uint64 length);
	/// The library took messages, so a socket that waits for room reads on.
	void ReadOn();

private:
	friend class FLiberaEditorTransportValidationTest;
	struct FImpl;
	TUniquePtr<FImpl> Impl;
};
