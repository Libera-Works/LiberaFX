// FLiberaEditorTransport::FImpl (private): TLS socket, send queue and the worker thread.
// Methods are in LiberaEditorTransportImpl.cpp.
#pragma once
#include "LiberaEditorTransport.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#if WITH_DEV_AUTOMATION_TESTS && LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL
#include "Misc/AutomationTest.h"
#endif

#if LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL
#include "SocketSubsystem.h"
#pragma push_macro("UI")
#pragma push_macro("min")
#pragma push_macro("max")
#pragma push_macro("GetObject")
#undef UI
// OpenSSL's UI typedef conflicts with UE's UI namespace.
#define UI LIBERA_OPENSSL_UI
// libwebsockets includes windows.h: route it through UE so its macros do not
// leak into later unity-build translation units.
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include "Windows/AllowWindowsPlatformAtomics.h"
#endif
THIRD_PARTY_INCLUDES_START
#include <libwebsockets.h>
#include <openssl/crypto.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END
#if PLATFORM_WINDOWS
#include "Windows/HideWindowsPlatformAtomics.h"
#include "Windows/HideWindowsPlatformTypes.h"
#endif
#pragma pop_macro("GetObject")
#pragma pop_macro("max")
#pragma pop_macro("min")
#pragma pop_macro("UI")
#endif

struct FLiberaEditorTransport::FImpl
{
	static constexpr unsigned int DnsTimeoutSeconds = 5;
	static constexpr unsigned int ConnectTimeoutSeconds = 10;
	static constexpr int32 MaxTextBytes = 1024 * 1024;
	static constexpr size_t MaxSendBytes = 4 * 1024 * 1024; // for answers; twice as much for the library
	static constexpr size_t MaxSendMessages = 32;
	static constexpr size_t MaxWaiting = 64;

	const LiberaLivePreviewHandle Preview;
	const uint64 Socket;
	std::string Host, Path;
	uint16 Port = 0;

	mutable std::mutex Mutex;
	std::deque<std::string> SendQueue; // guarded by Mutex
	size_t SendBytes = 0;
	std::atomic<bool> StopRequested{false};
	std::atomic<bool> Failed{false};
	std::atomic<bool> Over{true};
	std::atomic<bool> ReceivePaused{false};
	std::thread Worker;

	// The worker's own.
	char AccessToken[65] = {}; // empty until the library accepted the certificate
	bool AuthHeaderAdded = false;
	bool Connected = false;
	bool CloseSent = false;
	TArray<uint8> CurrentMessage;
	bool CurrentMessageIsText = false;
	std::deque<std::pair<TArray<uint8>, bool>> Waiting; // whole messages that the library had no room for

	FImpl(LiberaLivePreviewHandle preview, uint64 socket) : Preview(preview), Socket(socket) {}

	/// Gives the library what it takes. False: it refused, and the connection must end.
	bool Deliver();
	void SetFailure(const TCHAR* Reason);
	void CancelService();
	bool HasOutgoing() const;
	static bool IsValidHost(const FString& Value);

#if LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL
	struct FDnsQuery
	{
		std::mutex Mutex;
		std::condition_variable Changed;
		bool Complete = false;
		FString Address;
	};
	std::mutex ContextMutex;
	std::shared_ptr<FDnsQuery> DnsQuery;
	lws_context* Context = nullptr;
	lws* WebSocket = nullptr; // the worker's own

	void UpdateReceiveFlow(lws* socket, bool inReceiveCallback);
	bool ResolveHost(std::string& OutAddress);
	/// Asks the library, which gives the access token only for the invited editor.
	bool AcceptCertificate(X509* Certificate);
	bool VerifyCertificate(X509_STORE_CTX* StoreContext);
	static int OpenSslVerifyCallback(int PreverifyOk, X509_STORE_CTX* StoreContext);
	static int WebSocketCallback(lws* Wsi, enum lws_callback_reasons Reason, void* User, void* In, size_t Length);
	int Receive(lws* Wsi, void* In, size_t Length);
	int Write(lws* Wsi);
	void Connect();
	void Run();
#endif
};
