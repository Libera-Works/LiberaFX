#include "LiberaEditorTransportImpl.h"


bool FLiberaEditorTransport::FImpl::enqueueReceived(TArray<uint8>&& message)
{
	auto lock = std::lock_guard<std::mutex>(Mutex);
	if (!hasReceiveCapacity(static_cast<size_t>(message.Num())))
	{
		return false;
	}
	QueuedBytes += static_cast<size_t>(message.Num());
	ReceiveQueue.emplace_back(MoveTemp(message));
	return true;
}

void FLiberaEditorTransport::FImpl::CancelService()
{
#if LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL
	std::lock_guard<std::mutex> Lock(ContextMutex);
	if (DnsQuery)
	{
		DnsQuery->Changed.notify_all();
	}
	if (lws_context* ActiveContext = Context.load())
	{
		lws_cancel_service(ActiveContext);
	}
#endif
}

bool FLiberaEditorTransport::FImpl::ParseFingerprint(const FString& Text, std::array<uint8, FingerprintBytes>& OutBytes)
{
	if (Text.Len() != FingerprintBytes * 2)
	{
		return false;
	}

	for (int32 Index = 0; Index < static_cast<int32>(FingerprintBytes); ++Index)
	{
		const TCHAR High = Text[Index * 2];
		const TCHAR Low = Text[Index * 2 + 1];
		if (!IsHex(High) || !IsHex(Low))
		{
			return false;
		}

		auto HexValue = [](TCHAR Character) -> uint8
		{
			if (Character >= TEXT('0') && Character <= TEXT('9'))
			{
				return static_cast<uint8>(Character - TEXT('0'));
			}
			return static_cast<uint8>((Character | 0x20) - TEXT('a') + 10);
		};
		OutBytes[Index] = static_cast<uint8>((HexValue(High) << 4) | HexValue(Low));
	}
	return true;
}

bool FLiberaEditorTransport::FImpl::IsValidHost(const FString& Value)
{
	if (Value.IsEmpty() || Value.Len() > 253 || Value.TrimStartAndEnd() != Value)
	{
		return false;
	}

	for (TCHAR Character : Value)
	{
		const bool bAllowed =
			(Character >= TEXT('a') && Character <= TEXT('z')) ||
			(Character >= TEXT('A') && Character <= TEXT('Z')) ||
			(Character >= TEXT('0') && Character <= TEXT('9')) ||
			Character == TEXT('.') || Character == TEXT('-') ||
			Character == TEXT(':') || Character == TEXT('[') || Character == TEXT(']');
		if (!bAllowed)
		{
			return false;
		}
	}
	return true;
}

bool FLiberaEditorTransport::FImpl::IsValidToken(const FString& Value)
{
	if (Value.Len() != 64)
	{
		return false;
	}
	for (TCHAR Character : Value)
	{
		if (!((Character >= TEXT('0') && Character <= TEXT('9')) ||
			(Character >= TEXT('A') && Character <= TEXT('F')) ||
			(Character >= TEXT('a') && Character <= TEXT('f'))))
		{
			return false;
		}
	}
	return true;
}

#if (LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL)
bool FLiberaEditorTransport::FImpl::ResolveHost(std::string& OutAddress)
{
	FString ResolveName = Host;
	if (ResolveName.StartsWith(TEXT("[")) && ResolveName.EndsWith(TEXT("]")))
	{
		ResolveName = ResolveName.Mid(1, ResolveName.Len() - 2);
	}
	if (auto numeric = SocketSubsystem->GetAddressFromString(ResolveName))
	{
		auto address = numeric->ToString(false).Replace(TEXT("["), TEXT("")).Replace(TEXT("]"), TEXT(""));
		auto encoded = FTCHARToUTF8(*address);
		OutAddress.assign(encoded.Get(), encoded.Length());
		return true;
	}

	auto query = std::make_shared<FDnsQuery>();
	{
		auto lock = std::lock_guard<std::mutex>(ContextMutex);
		if (DnsQuery)
		{
			auto queryLock = std::lock_guard<std::mutex>(DnsQuery->Mutex);
			if (!DnsQuery->Complete)
			{
				SetFailure(TEXT("A previous DNS query is still pending"));
				return false;
			}
		}
		DnsQuery = query;
	}
	const auto service = FString::FromInt(Port);
	// UE owns the resolver task; its callback never captures the transport.
	SocketSubsystem->GetAddressInfoAsync([query](FAddressInfoResult result)
	{
		auto lock = std::lock_guard<std::mutex>(query->Mutex);
		if (result.ReturnCode == SE_NO_ERROR)
		{
			for (const auto& entry : result.Results)
			{
				auto address = entry.Address->ToString(false).Replace(TEXT("["), TEXT("")).Replace(TEXT("]"), TEXT(""));
				if (query->Address.IsEmpty() || !address.Contains(TEXT(":")))
				{
					query->Address = MoveTemp(address);
					if (!query->Address.Contains(TEXT(":"))) { break; }
				}
			}
		}
		query->Complete = true;
		query->Changed.notify_all();
	}, *ResolveName, *service, EAddressInfoFlags::Default, NAME_None, ESocketType::SOCKTYPE_Streaming);
	auto lock = std::unique_lock<std::mutex>(query->Mutex);
	const auto ready = query->Changed.wait_for(lock, std::chrono::seconds(DnsTimeoutSeconds), [this, query]
	{
		return query->Complete || StopRequested.load();
	});
	if (StopRequested.load()) { return false; }
	if (!ready || query->Address.IsEmpty())
	{
		SetFailure(ready ? TEXT("DNS resolution failed") : TEXT("DNS resolution timed out"));
		return false;
	}
	const auto encoded = FTCHARToUTF8(*query->Address);
	OutAddress.assign(encoded.Get(), encoded.Length());
	return true;
}
#endif

#if (LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL)
bool FLiberaEditorTransport::FImpl::VerifyCertificatePin(X509_STORE_CTX* StoreContext)
{
	if (StoreContext == nullptr)
	{
		SetFailure(TEXT("TLS certificate verification failed"));
		return false;
	}

	const int32 Depth = X509_STORE_CTX_get_error_depth(StoreContext);
	if (Depth > 0)
	{
		if (PinConfirmed.load())
		{
			X509_STORE_CTX_set_error(StoreContext, X509_V_OK);
			return true;
		}
		SetFailure(TEXT("TLS certificate verification failed"));
		return false;
	}

	X509* Certificate = X509_STORE_CTX_get_current_cert(StoreContext);
	if (!IsCertificatePinMatch(Certificate, ExpectedFingerprint))
	{
		SetFailure(TEXT("TLS certificate pin mismatch"));
		return false;
	}

	PinConfirmed.store(true);
	X509_STORE_CTX_set_error(StoreContext, X509_V_OK);
	return true;
}
#endif

#if (LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL)
int FLiberaEditorTransport::FImpl::WebSocketCallback(
	struct lws* Wsi,
	enum lws_callback_reasons Reason,
	void* User,
	void* In,
	size_t Length)
{
	(void)User;
	FImpl* State = Wsi != nullptr
		? static_cast<FImpl*>(lws_context_user(lws_get_context(Wsi)))
		: nullptr;
	if (State == nullptr)
	{
		return 1;
	}

	switch (Reason)
	{
	case LWS_CALLBACK_OPENSSL_PERFORM_SERVER_CERT_VERIFICATION:
	{
		auto* StoreContext = static_cast<X509_STORE_CTX*>(User);
		if (!State->VerifyCertificatePin(StoreContext))
		{
			return 1;
		}
		return 0;
	}
	case LWS_CALLBACK_CLIENT_APPEND_HANDSHAKE_HEADER:
	{
		if (!State->PinConfirmed.load())
		{
			State->SetFailure(TEXT("TLS certificate pin was not verified"));
			return 1;
		}

		bool Expected = false;
		if (!State->AuthHeaderAdded.compare_exchange_strong(Expected, true))
		{
			State->SetFailure(TEXT("Redirects are not allowed"));
			return 1;
		}

		auto** HeaderPosition = static_cast<unsigned char**>(In);
		const auto* HeaderName = reinterpret_cast<const unsigned char*>("X-LiberaFx-Preview-Token:");
		const FTCHARToUTF8 EncodedToken(*State->AccessToken);
		const auto* HeaderValue = reinterpret_cast<const unsigned char*>(EncodedToken.Get());
		const size_t HeaderValueLength = static_cast<size_t>(EncodedToken.Length());
		if (HeaderPosition == nullptr || *HeaderPosition == nullptr ||
			lws_add_http_header_by_name(Wsi, HeaderName, HeaderValue, static_cast<int>(HeaderValueLength), HeaderPosition,
				*HeaderPosition + Length) != 0)
		{
			State->SetFailure(TEXT("Could not prepare the authenticated handshake"));
			return 1;
		}
		return 0;
	}
	case LWS_CALLBACK_CLIENT_FILTER_PRE_ESTABLISH:
		if (!State->PinConfirmed.load() || !State->AuthHeaderAdded.load())
		{
			State->SetFailure(TEXT("TLS authentication was not confirmed"));
			return 1;
		}
		return 0;
	case LWS_CALLBACK_CLIENT_ESTABLISHED:
		if (!State->PinConfirmed.load() || !State->AuthHeaderAdded.load())
		{
			State->SetFailure(TEXT("TLS authentication was not confirmed"));
			return 1;
		}
		State->Connected.store(true);
		State->SetStatus(TEXT("Connected"));
		return 0;
	case LWS_CALLBACK_CLIENT_RECEIVE:
	{
		if (State->StopRequested.load())
		{
			lws_close_reason(Wsi, LWS_CLOSE_STATUS_NORMAL, nullptr, 0);
			State->CloseSent.store(true);
			return -1;
		}
		if (lws_is_first_fragment(Wsi))
		{
			State->CurrentMessage.Reset();
			State->CurrentMessageIsBinary = lws_frame_is_binary(Wsi) != 0;
			if (!State->CurrentMessageIsBinary)
			{
				State->SetFailure(TEXT("Text messages are not accepted"));
				return -1;
			}
		}

		if (!State->CurrentMessageIsBinary ||
			Length > MaxMessageBytes - static_cast<size_t>(State->CurrentMessage.Num()))
		{
			State->SetFailure(TEXT("Incoming message limit exceeded"));
			return -1;
		}

		{
			std::lock_guard<std::mutex> Lock(State->Mutex);
			if (!State->hasReceiveCapacity(static_cast<size_t>(State->CurrentMessage.Num()) + Length))
			{
				State->Status = TEXT("Receive flow-control budget exceeded");
				State->Failed.store(true);
				State->StateChanged.notify_all();
				return -1;
			}
		}

		if (Length > 0)
		{
			const auto* Bytes = static_cast<const uint8_t*>(In);
			State->CurrentMessage.Append(Bytes, static_cast<int32>(Length));
		}

		if (lws_is_final_fragment(Wsi) && lws_remaining_packet_payload(Wsi) == 0)
		{
			if (!State->enqueueReceived(MoveTemp(State->CurrentMessage)))
			{
				State->SetFailure(TEXT("Receive flow-control budget exceeded"));
				return -1;
			}
			State->CurrentMessage.Reset();
			State->updateReceiveFlow(Wsi, true);
		}
		return 0;
	}
	case LWS_CALLBACK_CLIENT_WRITEABLE:
	{
		if (State->StopRequested.load())
		{
			lws_close_reason(Wsi, LWS_CLOSE_STATUS_NORMAL, nullptr, 0);
			State->CloseSent.store(true);
			return -1;
		}

		static constexpr char ResyncMessage[] = "{\"type\":\"resync\"}";
		auto message = TArray<uint8>{};
		if (State->ResyncRequested.exchange(false))
			message.Append(reinterpret_cast<const uint8*>(ResyncMessage), sizeof(ResyncMessage) - 1);
		else
		{
			auto lock = std::lock_guard<std::mutex>(State->Mutex);
			if (State->SendQueue.empty()) return 0;
			message = MoveTemp(State->SendQueue.front());
			State->SendBytes -= message.Num();
			State->SendQueue.pop_front();
		}
		auto buffer = std::vector<unsigned char>(LWS_PRE + message.Num());
		std::memcpy(buffer.data() + LWS_PRE, message.GetData(), message.Num());
		auto written = lws_write(Wsi, buffer.data() + LWS_PRE, message.Num(), LWS_WRITE_TEXT);
		if (written != message.Num())
		{
			State->SetFailure(TEXT("Could not send preview feedback"));
			return -1;
		}
		if (State->HasOutgoing()) lws_callback_on_writable(Wsi);
		return 0;
	}
	case LWS_CALLBACK_CLIENT_CONNECTION_ERROR:
		if (!State->StopRequested.load() && !State->Failed.load())
		{
			State->SetFailure(TEXT("Connection failed"));
		}
		State->Connected.store(false);
		return 0;
	case LWS_CALLBACK_CLIENT_CLOSED:
		State->Connected.store(false);
		if (!State->StopRequested.load() && !State->Failed.load())
		{
			State->SetFailure(TEXT("Disconnected"));
		}
		return 0;
	default:
		return 0;
	}
}
#endif

#if (LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL)
void FLiberaEditorTransport::FImpl::Run()
{
	FTCHARToUTF8 HostUtf8(*Host);
	const std::string HostName(HostUtf8.Get(), HostUtf8.Length());
	std::string NumericAddress;
	if (!ResolveHost(NumericAddress))
	{
		if (StopRequested.load())
		{
			SetStatus(TEXT("Stopped"));
		}
		return;
	}

	SSL_CTX* SslContext = SSL_CTX_new(TLS_client_method());
	if (SslContext == nullptr)
	{
		SetFailure(TEXT("Could not initialize TLS"));
		return;
	}

	SSL_CTX_set_app_data(SslContext, this);
	if (SSL_CTX_set_min_proto_version(SslContext, TLS1_2_VERSION) != 1)
	{
		SSL_CTX_free(SslContext);
		SetFailure(TEXT("Could not configure TLS"));
		return;
	}
	SSL_CTX_set_verify(SslContext, SSL_VERIFY_PEER, OpenSslVerifyCallback);

	static const lws_protocols Protocols[] = {
		{"liberafx-preview-v3", WebSocketCallback, 0, 64 * 1024},
		{nullptr, nullptr, 0, 0}
	};

	lws_context_creation_info ContextInfo{};
	ContextInfo.port = CONTEXT_PORT_NO_LISTEN;
	ContextInfo.protocols = Protocols;
	ContextInfo.user = this;
	ContextInfo.timeout_secs = ConnectTimeoutSeconds;
	ContextInfo.ws_ping_pong_interval = 5;
	ContextInfo.provided_client_ssl_ctx = SslContext;
	ContextInfo.options = 0;

	lws_context* NewContext = lws_create_context(&ContextInfo);
	if (NewContext == nullptr)
	{
		SSL_CTX_free(SslContext);
		SetFailure(TEXT("Could not initialize secure WebSocket transport"));
		return;
	}
	{
		std::lock_guard<std::mutex> Lock(ContextMutex);
		Context.store(NewContext);
	}
	if (StopRequested.load())
	{
		{
			std::lock_guard<std::mutex> Lock(ContextMutex);
			Context.store(nullptr);
		}
		lws_context_destroy(NewContext);
		SSL_CTX_free(SslContext);
		SetStatus(TEXT("Stopped"));
		return;
	}

	lws_client_connect_info ConnectInfo{};
	ConnectInfo.context = NewContext;
	ConnectInfo.address = NumericAddress.c_str();
	ConnectInfo.port = Port;
	ConnectInfo.ssl_connection = LCCSCF_USE_SSL | LCCSCF_SKIP_SERVER_CERT_HOSTNAME_CHECK;
	ConnectInfo.path = PackagePreview ? "/preview?protocol=3&unrealPackagePreview=1" : "/preview?protocol=3";
	ConnectInfo.host = HostName.c_str();
	ConnectInfo.protocol = nullptr;
	ConnectInfo.ietf_version_or_minus_one = -1;
	ConnectInfo.pwsi = &WebSocket;
	ConnectInfo.local_protocol_name = Protocols[0].name;

	lws* InitialSocket = lws_client_connect_via_info(&ConnectInfo);
	if (InitialSocket == nullptr)
	{
		SetFailure(TEXT("Connection failed"));
	}

	auto CloseDeadline = (std::chrono::steady_clock::time_point::max)();
	while (!Failed.load())
	{
		updateReceiveFlow(WebSocket, false);
		// Receiving a frame may rearm LWS's heartbeat after its application callback.
		if (ReceivePaused && Connected.load() && WebSocket)
			lws_set_timeout(WebSocket, NO_PENDING_TIMEOUT, 0);
		if (StopRequested.load())
		{
			if (CloseDeadline == (std::chrono::steady_clock::time_point::max)())
			{
				CloseDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
			}
			if (!Connected.load() || WebSocket == nullptr || std::chrono::steady_clock::now() >= CloseDeadline)
			{
				break;
			}
			if (!CloseSent.load())
			{
				lws_callback_on_writable(WebSocket);
			}
			// Keep the existing bounded close deadline serviced even with RX suspended.
			lws_set_timer_usecs(WebSocket, 100000);
		}
		else if ((ResyncRequested.load() || HasOutgoing()) && Connected.load() && WebSocket != nullptr)
		{
			lws_callback_on_writable(WebSocket);
		}
		if (lws_service(NewContext, 100) < 0 && !StopRequested.load())
		{
			SetFailure(TEXT("Connection failed"));
			break;
		}
		if (StopRequested.load() && CloseSent.load() && !Connected.load())
		{
			break;
		}
	}

	Connected.store(false);
	{
		std::lock_guard<std::mutex> Lock(ContextMutex);
		Context.store(nullptr);
	}
	lws_context_destroy(NewContext);
	SSL_CTX_free(SslContext);
	if (StopRequested.load())
	{
		SetStatus(TEXT("Stopped"));
	}
	else if (!Failed.load())
	{
		SetStatus(TEXT("Disconnected"));
	}
}
#endif
