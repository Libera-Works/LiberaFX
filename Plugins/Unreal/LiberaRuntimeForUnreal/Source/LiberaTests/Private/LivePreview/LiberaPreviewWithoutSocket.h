#pragma once

#include "LiberaEditorConnectionComponent.h"
#include "LiberaEditorConnectionState.h"

/// Drives the package preview without a socket: frames go straight in and TickComponent evaluates them.
struct FLiberaPreviewWithoutSocket
{
    static FLiberaEditorConnectionState* StateOf(const ULiberaEditorConnectionComponent& connection)
    {
        return static_cast<FLiberaEditorConnectionState*>(connection.State.Get());
    }
    static bool Begin(ULiberaEditorConnectionComponent& connection)
    {
        if (connection.State || !connection.BeginConnection()) return false;
        const auto held = connection.State; // the connection may end inside a call
        auto* state = StateOf(connection);
        state->testsWithoutSocket = true;
        // The library checks the bytes of the certificate, whatever they are: SHA-256 of "abc".
        held->Connect(FString::Printf(TEXT("{\"type\":\"liberafx_preview_connection\",\"version\":1,\"host\":\"127.0.0.1\",\"port\":8766,")
            TEXT("\"accessToken\":\"%s\",\"certificateFingerprint\":\"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad\"}"),
            *FString::ChrN(64, TEXT('a'))));
        state->Update();
        return state->ShowStatus() && connection.bIsConnected;
    }
    static bool Receive(ULiberaEditorConnectionComponent& connection, TConstArrayView<uint8> message)
    {
        const auto state = connection.State;
        return state && StateOf(connection)->ReceiveWithoutSocket(message);
    }
    // #179 the previewed effect (index 0) and its preview motion copies.
    static int32 Count(const ULiberaEditorConnectionComponent& connection)
    {
        const auto* state = StateOf(connection);
        return state && state->target.IsValid() ? 1 + state->previewCopies.Num() : 0;
    }
    static ULiberaEffectComponent* Instance(const ULiberaEditorConnectionComponent& connection, int32 index)
    {
        const auto* state = StateOf(connection);
        if (!state || index == 0) return state ? state->target.Get() : nullptr;
        return state->previewCopies.IsValidIndex(index - 1) ? state->previewCopies[index - 1].Get() : nullptr;
    }
};
