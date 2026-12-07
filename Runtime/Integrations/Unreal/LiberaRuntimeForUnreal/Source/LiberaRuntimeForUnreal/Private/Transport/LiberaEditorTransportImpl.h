// FLiberaEditorTransport::FImpl (private): TLS socket, framing, queues and the worker thread.
// Methods are in LiberaEditorTransportImpl.cpp.
#pragma once
#include "LiberaEditorTransport.h"

#include <array>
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

#if LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL
namespace LiberaEditorTransportDetail
{
	inline bool IsCertificatePinMatch(X509* Certificate, const std::array<uint8, 32>& ExpectedFingerprint)
	{
		if (Certificate == nullptr)
		{
			return false;
		}

		const int32 DerSize = i2d_X509(Certificate, nullptr);
		if (DerSize <= 0)
		{
			return false;
		}

		std::vector<uint8_t> Der(static_cast<size_t>(DerSize));
		unsigned char* DerCursor = Der.data();
		if (i2d_X509(Certificate, &DerCursor) != DerSize)
		{
			return false;
		}

		std::array<uint8, 32> ActualFingerprint{};
		if (SHA256(Der.data(), Der.size(), ActualFingerprint.data()) == nullptr)
		{
			return false;
		}
		return CRYPTO_memcmp(ActualFingerprint.data(), ExpectedFingerprint.data(), ActualFingerprint.size()) == 0;
	}
}
using namespace LiberaEditorTransportDetail;
#endif

struct FLiberaEditorTransport::FImpl
{
	static constexpr size_t FingerprintBytes = 32;
	static constexpr size_t MaxMessageBytes = 128ull * 1024ull * 1024ull + 48ull;
	static constexpr size_t MaxQueuedMessages = 64;
	static constexpr size_t MaxQueuedBytes = 256ull * 1024ull * 1024ull;
	static constexpr unsigned int DnsTimeoutSeconds = 5;
	static constexpr unsigned int ConnectTimeoutSeconds = 10;

	mutable std::mutex Mutex;
	std::condition_variable StateChanged;
	std::deque<TArray<uint8>> ReceiveQueue;
	std::deque<TArray<uint8>> SendQueue;
	size_t SendBytes = 0;
	size_t QueuedBytes = 0;
	FString Status = TEXT("Stopped");
	std::atomic<bool> StopRequested{false};
	std::atomic<bool> Failed{false};
	std::atomic<bool> Connected{false};
	std::atomic<bool> PinConfirmed{false};
	bool PackagePreview = false;
	std::atomic<bool> AuthHeaderAdded{false};
	std::atomic<bool> ResyncRequested{false};
	std::atomic<bool> CloseSent{false};
	std::mutex ContextMutex;
	std::thread Worker;

	FString Host;
	uint16 Port = 8766;
	FString AccessToken;
	std::array<uint8, FingerprintBytes> ExpectedFingerprint{};
	TArray<uint8> CurrentMessage;
	bool CurrentMessageIsBinary = false;
	bool ReceivePaused = false;

	bool hasReceiveCapacity(size_t additionalBytes) const
	{
		return ReceiveQueue.size() < MaxQueuedMessages && QueuedBytes <= MaxQueuedBytes &&
			additionalBytes <= MaxQueuedBytes - QueuedBytes;
	}

	bool enqueueReceived(TArray<uint8>&& message);

	bool updateReceivePaused()
	{
		auto lock = std::lock_guard<std::mutex>(Mutex);
		// Reserve one complete, maximum-size message before permitting its first fragment.
		auto pause = !StopRequested.load() && !hasReceiveCapacity(MaxMessageBytes);
		if (pause == ReceivePaused) return false;
		ReceivePaused = pause;
		return true;
	}

#if LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL
	struct FDnsQuery
	{
		std::mutex Mutex;
		std::condition_variable Changed;
		bool Complete = false;
		FString Address;
	};
	ISocketSubsystem* SocketSubsystem = nullptr;
	std::shared_ptr<FDnsQuery> DnsQuery;
	std::atomic<lws_context*> Context{nullptr};
	lws* WebSocket = nullptr;

	void updateReceiveFlow(lws* socket, bool inReceiveCallback)
	{
		if (!socket || !Connected.load() || !updateReceivePaused()) return;
		// Paused reads cannot consume PONGs; suspend only the established-socket heartbeat.
		lws_set_timeout(socket, ReceivePaused ? NO_PENDING_TIMEOUT : PENDING_TIMEOUT_WS_PONG_CHECK_SEND_PING,
			ReceivePaused ? 0 : 5);
		auto enable = ReceivePaused ? 0 : 1;
		if (!inReceiveCallback) enable |= LWS_RXFLOW_REASON_FLAG_PROCESS_NOW;
		lws_rx_flow_control(socket, enable);
	}
#endif

	void SetStatus(const TCHAR* NewStatus)
	{
		{
			std::lock_guard<std::mutex> Lock(Mutex);
			Status = NewStatus;
		}
		StateChanged.notify_all();
	}

	void SetFailure(const TCHAR* NewStatus)
	{
		bool Expected = false;
		if (Failed.compare_exchange_strong(Expected, true))
		{
			SetStatus(NewStatus);
		}
	}

	void CancelService();

	bool HasOutgoing()
	{
		auto lock = std::lock_guard<std::mutex>(Mutex);
		return !SendQueue.empty();
	}

	static bool IsHex(TCHAR Character)
	{
		return (Character >= TEXT('0') && Character <= TEXT('9')) ||
			(Character >= TEXT('a') && Character <= TEXT('f')) ||
			(Character >= TEXT('A') && Character <= TEXT('F'));
	}

	static bool ParseFingerprint(const FString& Text, std::array<uint8, FingerprintBytes>& OutBytes);

	static bool IsValidHost(const FString& Value);

	static bool IsValidToken(const FString& Value);

#if LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL
	bool ResolveHost(std::string& OutAddress);

	bool VerifyCertificatePin(X509_STORE_CTX* StoreContext);

	static int OpenSslVerifyCallback(int PreverifyOk, X509_STORE_CTX* StoreContext)
	{
		(void)PreverifyOk;
		SSL* Ssl = static_cast<SSL*>(X509_STORE_CTX_get_ex_data(StoreContext, SSL_get_ex_data_X509_STORE_CTX_idx()));
		SSL_CTX* SslContext = Ssl != nullptr ? SSL_get_SSL_CTX(Ssl) : nullptr;
		auto* State = SslContext != nullptr ? static_cast<FImpl*>(SSL_CTX_get_app_data(SslContext)) : nullptr;
		return State != nullptr && State->VerifyCertificatePin(StoreContext) ? 1 : 0;
	}

	static int WebSocketCallback(
		struct lws* Wsi,
		enum lws_callback_reasons Reason,
		void* User,
		void* In,
		size_t Length);

	void Run();

#else
	void Run()
	{
		SetFailure(TEXT("Secure Editor transport is unavailable on this platform"));
	}
#endif
};
