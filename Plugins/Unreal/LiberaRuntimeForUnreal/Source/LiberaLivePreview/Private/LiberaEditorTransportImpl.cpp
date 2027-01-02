#include "LiberaEditorTransportImpl.h"

#include <utility>

bool FLiberaEditorTransport::FImpl::Deliver()
{
	while (!Waiting.empty())
	{
		const auto& [bytes, isText] = Waiting.front();
		const auto result = libera_live_preview_socket_received(Preview, Socket, bytes.GetData(), bytes.Num(), isText ? 1 : 0);
		if (result == LIBERA_BUSY) return true;
		if (result != LIBERA_OK) return false;
		Waiting.pop_front();
	}
	return true;
}

void FLiberaEditorTransport::FImpl::SetFailure(const TCHAR* Reason)
{
	if (!Failed.exchange(true) && !StopRequested.load())
		UE_LOG(LogTemp, Display, TEXT("LIBERA FX preview connection ended: %s."), Reason);
}

void FLiberaEditorTransport::FImpl::CancelService()
{
#if LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL
	std::lock_guard<std::mutex> Lock(ContextMutex);
	if (DnsQuery)
	{
		// Its lock: the worker may be between its look at StopRequested and its wait.
		std::lock_guard<std::mutex> QueryLock(DnsQuery->Mutex);
		DnsQuery->Changed.notify_all();
	}
	if (Context) lws_cancel_service(Context);
#endif
}

bool FLiberaEditorTransport::FImpl::HasOutgoing() const
{
	auto lock = std::lock_guard<std::mutex>(Mutex);
	return !SendQueue.empty();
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

#if LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL
void FLiberaEditorTransport::FImpl::UpdateReceiveFlow(lws* socket, bool inReceiveCallback)
{
	const auto pause = !Waiting.empty() && !StopRequested.load();
	if (!socket || !Connected || pause == ReceivePaused.load()) return;
	ReceivePaused.store(pause);
	// No time-out while reads are paused (a PONG could not be read), and none afterwards: libwebsockets 3 closes the socket when
	// PENDING_TIMEOUT_WS_PONG_CHECK_SEND_PING runs out, and on a busy socket nothing ends it before.
	lws_set_timeout(socket, NO_PENDING_TIMEOUT, 0);
	auto enable = pause ? 0 : 1;
	if (!inReceiveCallback) enable |= LWS_RXFLOW_REASON_FLAG_PROCESS_NOW;
	lws_rx_flow_control(socket, enable);
}

bool FLiberaEditorTransport::FImpl::ResolveHost(std::string& OutAddress)
{
	auto* SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (SocketSubsystem == nullptr)
	{
		SetFailure(TEXT("the platform has no sockets"));
		return false;
	}
	auto ResolveName = FString(UTF8_TO_TCHAR(Host.c_str()));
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
		SetFailure(ready ? TEXT("the name of the computer was not found") : TEXT("asking for the name of the computer took too long"));
		return false;
	}
	const auto encoded = FTCHARToUTF8(*query->Address);
	OutAddress.assign(encoded.Get(), encoded.Length());
	return true;
}

bool FLiberaEditorTransport::FImpl::AcceptCertificate(X509* Certificate)
{
	const int32 DerSize = Certificate ? i2d_X509(Certificate, nullptr) : 0;
	if (DerSize <= 0) return false;
	std::vector<uint8_t> Der(static_cast<size_t>(DerSize));
	unsigned char* DerCursor = Der.data();
	return i2d_X509(Certificate, &DerCursor) == DerSize &&
		libera_live_preview_check_certificate(Preview, Socket, Der.data(), Der.size(), AccessToken) == LIBERA_OK && AccessToken[0] != 0;
}

bool FLiberaEditorTransport::FImpl::VerifyCertificate(X509_STORE_CTX* StoreContext)
{
	// The editor's certificate is its own issuer: what counts is the certificate itself, at depth 0.
	const auto accepted = StoreContext && (X509_STORE_CTX_get_error_depth(StoreContext) > 0
		? AccessToken[0] != 0 : AcceptCertificate(X509_STORE_CTX_get_current_cert(StoreContext)));
	if (!accepted)
	{
		SetFailure(TEXT("the certificate is not the one of the invited editor"));
		return false;
	}
	X509_STORE_CTX_set_error(StoreContext, X509_V_OK);
	return true;
}

int FLiberaEditorTransport::FImpl::OpenSslVerifyCallback(int PreverifyOk, X509_STORE_CTX* StoreContext)
{
	(void)PreverifyOk;
	SSL* Ssl = static_cast<SSL*>(X509_STORE_CTX_get_ex_data(StoreContext, SSL_get_ex_data_X509_STORE_CTX_idx()));
	SSL_CTX* SslContext = Ssl != nullptr ? SSL_get_SSL_CTX(Ssl) : nullptr;
	auto* State = SslContext != nullptr ? static_cast<FImpl*>(SSL_CTX_get_app_data(SslContext)) : nullptr;
	return State != nullptr && State->VerifyCertificate(StoreContext) ? 1 : 0;
}

int FLiberaEditorTransport::FImpl::Receive(lws* Wsi, void* In, size_t Length)
{
	if (lws_is_first_fragment(Wsi))
	{
		CurrentMessage.Reset();
		CurrentMessageIsText = lws_frame_is_binary(Wsi) == 0;
	}
	if (Length > 0) CurrentMessage.Append(static_cast<const uint8*>(In), static_cast<int32>(Length));
	if (static_cast<uint64>(CurrentMessage.Num()) > LIBERA_LIVE_PREVIEW_MAXIMUM_MESSAGE || (CurrentMessageIsText && CurrentMessage.Num() > 0))
	{
		// The library refuses it and says so; the rest of it is not read.
		libera_live_preview_socket_received(Preview, Socket, CurrentMessage.GetData(), CurrentMessage.Num(), CurrentMessageIsText ? 1 : 0);
		SetFailure(CurrentMessageIsText ? TEXT("the editor sent text") : TEXT("a message is too large"));
		return -1;
	}
	if (lws_is_final_fragment(Wsi) && lws_remaining_packet_payload(Wsi) == 0)
	{
		Waiting.emplace_back(MoveTemp(CurrentMessage), CurrentMessageIsText);
		CurrentMessage.Reset();
		if (!Deliver() || Waiting.size() > MaxWaiting)
		{
			SetFailure(TEXT("a message was refused"));
			return -1;
		}
		UpdateReceiveFlow(Wsi, true);
	}
	return 0;
}

int FLiberaEditorTransport::FImpl::Write(lws* Wsi)
{
	auto message = std::string{};
	{
		auto lock = std::lock_guard<std::mutex>(Mutex);
		if (SendQueue.empty()) return 0;
		message = std::move(SendQueue.front());
		SendBytes -= message.size();
		SendQueue.pop_front();
	}
	auto buffer = std::vector<unsigned char>(LWS_PRE + message.size());
	std::memcpy(buffer.data() + LWS_PRE, message.data(), message.size());
	if (lws_write(Wsi, buffer.data() + LWS_PRE, message.size(), LWS_WRITE_TEXT) != static_cast<int>(message.size()))
	{
		SetFailure(TEXT("an answer could not be sent"));
		return -1;
	}
	if (HasOutgoing()) lws_callback_on_writable(Wsi);
	return 0;
}

int FLiberaEditorTransport::FImpl::WebSocketCallback(lws* Wsi, enum lws_callback_reasons Reason, void* User, void* In, size_t Length)
{
	FImpl* State = Wsi != nullptr ? static_cast<FImpl*>(lws_context_user(lws_get_context(Wsi))) : nullptr;
	if (State == nullptr) return 1;
	const auto stopped = [State, Wsi]
	{
		if (!State->StopRequested.load()) return false;
		lws_close_reason(Wsi, LWS_CLOSE_STATUS_NORMAL, nullptr, 0);
		State->CloseSent = true;
		return true;
	};
	switch (Reason)
	{
	case LWS_CALLBACK_OPENSSL_PERFORM_SERVER_CERT_VERIFICATION:
		return State->VerifyCertificate(static_cast<X509_STORE_CTX*>(User)) ? 0 : 1;
	case LWS_CALLBACK_CLIENT_APPEND_HANDSHAKE_HEADER:
	{
		if (State->AccessToken[0] == 0)
		{
			State->SetFailure(TEXT("the certificate was not checked"));
			return 1;
		}
		if (std::exchange(State->AuthHeaderAdded, true))
		{
			State->SetFailure(TEXT("redirects are not allowed"));
			return 1;
		}
		auto** HeaderPosition = static_cast<unsigned char**>(In);
		if (HeaderPosition == nullptr || *HeaderPosition == nullptr ||
			lws_add_http_header_by_name(Wsi, reinterpret_cast<const unsigned char*>("X-LiberaFx-Preview-Token:"),
				reinterpret_cast<const unsigned char*>(State->AccessToken), static_cast<int>(std::strlen(State->AccessToken)), HeaderPosition,
				*HeaderPosition + Length) != 0)
		{
			State->SetFailure(TEXT("the handshake could not be prepared"));
			return 1;
		}
		return 0;
	}
	case LWS_CALLBACK_CLIENT_FILTER_PRE_ESTABLISH:
	case LWS_CALLBACK_CLIENT_ESTABLISHED:
		if (State->AccessToken[0] == 0 || !State->AuthHeaderAdded)
		{
			State->SetFailure(TEXT("the certificate was not checked"));
			return 1;
		}
		if (Reason == LWS_CALLBACK_CLIENT_FILTER_PRE_ESTABLISH) return 0;
		if (libera_live_preview_socket_opened(State->Preview, State->Socket) != LIBERA_OK)
		{
			State->SetFailure(TEXT("it is no longer wanted"));
			return -1;
		}
		State->Connected = true;
		return 0;
	case LWS_CALLBACK_CLIENT_RECEIVE:
		return stopped() ? -1 : State->Receive(Wsi, In, Length);
	case LWS_CALLBACK_CLIENT_WRITEABLE:
		return stopped() ? -1 : State->Write(Wsi);
	case LWS_CALLBACK_CLIENT_CONNECTION_ERROR:
		State->SetFailure(TEXT("the editor could not be reached"));
		State->Connected = false;
		return 0;
	case LWS_CALLBACK_CLIENT_CLOSED:
		State->SetFailure(TEXT("the socket was closed"));
		State->Connected = false;
		return 0;
	default:
		return 0;
	}
}

void FLiberaEditorTransport::FImpl::Run()
{
	Connect();
	libera_live_preview_socket_closed(Preview, Socket);
	Over.store(true);
}

void FLiberaEditorTransport::FImpl::Connect()
{
	std::string NumericAddress;
	if (!ResolveHost(NumericAddress)) return;

	SSL_CTX* SslContext = SSL_CTX_new(TLS_client_method());
	if (SslContext == nullptr)
	{
		SetFailure(TEXT("TLS could not start"));
		return;
	}

	SSL_CTX_set_app_data(SslContext, this);
	if (SSL_CTX_set_min_proto_version(SslContext, TLS1_2_VERSION) != 1)
	{
		SSL_CTX_free(SslContext);
		SetFailure(TEXT("TLS could not start"));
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
	// A PING about every 6 seconds on a quiet socket. It is for a PC that vanished (cable, sleep): only when something goes out does
	// TCP notice that nobody is there. An editor that hangs stays connected: each PING starts the time for its PONG again.
	ContextInfo.ws_ping_pong_interval = 5;
	ContextInfo.provided_client_ssl_ctx = SslContext;
	ContextInfo.options = 0;

	lws_context* NewContext = lws_create_context(&ContextInfo);
	if (NewContext == nullptr)
	{
		SSL_CTX_free(SslContext);
		SetFailure(TEXT("the WebSocket could not start"));
		return;
	}
	{
		std::lock_guard<std::mutex> Lock(ContextMutex);
		Context = NewContext;
	}

	lws_client_connect_info ConnectInfo{};
	ConnectInfo.context = NewContext;
	ConnectInfo.address = NumericAddress.c_str();
	ConnectInfo.port = Port;
	ConnectInfo.ssl_connection = LCCSCF_USE_SSL | LCCSCF_SKIP_SERVER_CERT_HOSTNAME_CHECK;
	ConnectInfo.path = Path.c_str();
	ConnectInfo.host = Host.c_str();
	ConnectInfo.protocol = nullptr;
	ConnectInfo.ietf_version_or_minus_one = -1;
	ConnectInfo.pwsi = &WebSocket;
	ConnectInfo.local_protocol_name = Protocols[0].name;
	if (!StopRequested.load() && lws_client_connect_via_info(&ConnectInfo) == nullptr) SetFailure(TEXT("the editor could not be reached"));

	auto CloseDeadline = (std::chrono::steady_clock::time_point::max)();
	while (!Failed.load())
	{
		if (!Deliver())
		{
			SetFailure(TEXT("a message was refused"));
			break;
		}
		UpdateReceiveFlow(WebSocket, false);
		// Receiving a frame may rearm LWS's heartbeat after its application callback.
		if (ReceivePaused.load() && Connected && WebSocket)
			lws_set_timeout(WebSocket, NO_PENDING_TIMEOUT, 0);
		if (StopRequested.load())
		{
			if (CloseDeadline == (std::chrono::steady_clock::time_point::max)())
				CloseDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
			if (!Connected || WebSocket == nullptr || std::chrono::steady_clock::now() >= CloseDeadline) break;
			if (!CloseSent) lws_callback_on_writable(WebSocket);
			// Keep the existing bounded close deadline serviced even with RX suspended.
			lws_set_timer_usecs(WebSocket, 100000);
		}
		else if (Connected && WebSocket != nullptr && HasOutgoing()) lws_callback_on_writable(WebSocket);
		if (lws_service(NewContext, 100) < 0) SetFailure(TEXT("the WebSocket stopped"));
	}

	{
		std::lock_guard<std::mutex> Lock(ContextMutex);
		Context = nullptr;
	}
	lws_context_destroy(NewContext);
	SSL_CTX_free(SslContext);
}
#endif
