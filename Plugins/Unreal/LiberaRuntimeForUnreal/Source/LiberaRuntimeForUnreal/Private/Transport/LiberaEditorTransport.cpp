#include "LiberaEditorTransport.h"
#include "LiberaEditorTransportImpl.h"

FLiberaEditorTransport::FLiberaEditorTransport()
	: Impl(MakeUnique<FImpl>())
{
}

FLiberaEditorTransport::~FLiberaEditorTransport()
{
	Stop();
}

bool FLiberaEditorTransport::Start(const FLiberaEditorTransportSettings& Settings, FString& OutError)
{
#if !LIBERA_WITH_EDITOR_TRANSPORT || !WITH_SSL
	(void)Settings;
	OutError = TEXT("Secure Editor transport is unavailable on this platform.");
	Impl->SetStatus(TEXT("Unavailable"));
	return false;
#else
	Stop();
	OutError.Reset();

	Impl->SocketSubsystem = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (Impl->SocketSubsystem == nullptr)
	{
		OutError = TEXT("Platform socket subsystem is unavailable.");
		Impl->SetStatus(TEXT("Unavailable"));
		return false;
	}

	if (!FImpl::IsValidHost(Settings.Host) || Settings.Port == 0 ||
		!FImpl::IsValidToken(Settings.AccessToken) ||
		!FImpl::ParseFingerprint(Settings.CertificateFingerprint, Impl->ExpectedFingerprint))
	{
		OutError = TEXT("Invalid host, port, access token, or certificate fingerprint.");
		Impl->SetStatus(TEXT("Invalid settings"));
		return false;
	}

	Impl->Host = Settings.Host;
	Impl->Port = Settings.Port;
	Impl->AccessToken = Settings.AccessToken;
	Impl->PackagePreview = Settings.PackagePreview;
	Impl->StopRequested.store(false);
	Impl->Failed.store(false);
	Impl->Connected.store(false);
	Impl->PinConfirmed.store(false);
	Impl->AuthHeaderAdded.store(false);
	Impl->ResyncRequested.store(false);
	Impl->CloseSent.store(false);
	Impl->WebSocket = nullptr;
	Impl->CurrentMessage.Reset();
	Impl->ReceivePaused = false;
	{
		std::lock_guard<std::mutex> Lock(Impl->Mutex);
		Impl->ReceiveQueue.clear();
		Impl->SendQueue.clear();
		Impl->SendBytes = 0;
		Impl->QueuedBytes = 0;
		Impl->Status = TEXT("Connecting");
	}

	Impl->Worker = std::thread([State = Impl.Get()]()
	{
		State->Run();
	});

	std::unique_lock<std::mutex> Lock(Impl->Mutex);
	const bool bReady = Impl->StateChanged.wait_for(
		Lock,
		std::chrono::seconds(FImpl::ConnectTimeoutSeconds + FImpl::DnsTimeoutSeconds + 2),
		[State = Impl.Get()]
	{
		return State->Connected.load() || State->Failed.load() || State->StopRequested.load();
	});
	const bool bConnected = bReady && Impl->Connected.load();
	if (!bConnected)
	{
		Lock.unlock();
		const TCHAR* FailureStatus = nullptr;
		if (!Impl->Failed.load())
		{
			Impl->SetFailure(bReady ? TEXT("Connection failed") : TEXT("Connection attempt timed out"));
			FailureStatus = bReady ? TEXT("Connection failed") : TEXT("Connection attempt timed out");
			OutError = bReady ? TEXT("Secure connection failed.") : TEXT("Secure connection attempt timed out.");
		}
		else
		{
			FailureStatus = TEXT("Connection failed verification or handshake");
			OutError = TEXT("Secure connection failed verification or handshake.");
		}
		Stop();
		Impl->SetStatus(FailureStatus);
		return false;
	}
	return true;
#endif
}

void FLiberaEditorTransport::Stop()
{
	if (!Impl)
	{
		return;
	}
	Impl->StopRequested.store(true);
	Impl->CancelService();
	if (Impl->Worker.joinable())
	{
		Impl->Worker.join();
	}
	Impl->Connected.store(false);
}

bool FLiberaEditorTransport::IsConnected() const
{
	return Impl && Impl->Connected.load();
}

bool FLiberaEditorTransport::TryReceive(TArray<uint8>& OutMessage)
{
	if (!Impl)
	{
		return false;
	}
	{
		std::lock_guard<std::mutex> Lock(Impl->Mutex);
		if (Impl->ReceiveQueue.empty())
		{
			return false;
		}
		OutMessage = MoveTemp(Impl->ReceiveQueue.front());
		Impl->QueuedBytes -= static_cast<size_t>(OutMessage.Num());
		Impl->ReceiveQueue.pop_front();
	}
	// Wake the socket worker; only that worker changes LWS read servicing.
	Impl->CancelService();
	return true;
}

void FLiberaEditorTransport::RequestResync()
{
	if (Impl && Impl->Connected.load())
	{
		Impl->ResyncRequested.store(true);
		Impl->CancelService();
	}
}

bool FLiberaEditorTransport::QueueText(const FString& Message)
{
	if (!Impl || !Impl->Connected.load()) return false;
	auto encoded = FTCHARToUTF8(*Message);
	if (encoded.Length() == 0 || encoded.Length() > 1024 * 1024) return false;
	{
		auto lock = std::lock_guard<std::mutex>(Impl->Mutex);
		if (Impl->SendQueue.size() >= 32 || Impl->SendBytes + encoded.Length() > 4 * 1024 * 1024) return false;
		auto bytes = TArray<uint8>{};
		bytes.Append(reinterpret_cast<const uint8*>(encoded.Get()), encoded.Length());
		Impl->SendBytes += bytes.Num();
		Impl->SendQueue.emplace_back(MoveTemp(bytes));
	}
	Impl->CancelService();
	return true;
}

FString FLiberaEditorTransport::GetStatus() const
{
	if (!Impl)
	{
		return TEXT("Stopped");
	}
	std::lock_guard<std::mutex> Lock(Impl->Mutex);
	return Impl->Status;
}

#if WITH_DEV_AUTOMATION_TESTS && LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLiberaEditorTransportValidationTest,
	"Libera.Runtime.EditorTransport.Validation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaEditorTransportValidationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;

	const FString ValidToken = TEXT("0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF");
	const FString ValidPin = TEXT("0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF");
	FString Error;

	{
		FLiberaEditorTransport Transport;
		FLiberaEditorTransportSettings Settings;
		Settings.AccessToken = ValidToken;
		Settings.CertificateFingerprint = ValidPin;
		Settings.Host = TEXT("localhost\r\nX-LiberaFx-Preview-Token: injected");
		TestFalse(TEXT("Reject host header injection before connecting"), Transport.Start(Settings, Error));
		TestEqual(TEXT("Invalid host status"), Transport.GetStatus(), FString(TEXT("Invalid settings")));
	}
	{
		FLiberaEditorTransport Transport;
		FLiberaEditorTransportSettings Settings;
		Settings.Host = TEXT("localhost/path");
		Settings.AccessToken = ValidToken;
		Settings.CertificateFingerprint = ValidPin;
		TestFalse(TEXT("Reject URL path in host before connecting"), Transport.Start(Settings, Error));
		TestEqual(TEXT("URL host rejected during settings validation"), Transport.GetStatus(), FString(TEXT("Invalid settings")));
	}
	{
		FLiberaEditorTransport Transport;
		FLiberaEditorTransportSettings Settings;
		Settings.Host = TEXT("localhost");
		Settings.CertificateFingerprint = ValidPin;
		TestFalse(TEXT("Reject missing access token before connecting"), Transport.Start(Settings, Error));
		TestEqual(TEXT("Missing token rejected during settings validation"), Transport.GetStatus(), FString(TEXT("Invalid settings")));
	}
	{
		FLiberaEditorTransport Transport;
		FLiberaEditorTransportSettings Settings;
		Settings.Host = TEXT("localhost");
		Settings.AccessToken = ValidToken;
		TestFalse(TEXT("Reject missing certificate pin before connecting"), Transport.Start(Settings, Error));
		TestEqual(TEXT("Missing pin rejected during settings validation"), Transport.GetStatus(), FString(TEXT("Invalid settings")));
	}
	{
		FLiberaEditorTransport Transport;
		FLiberaEditorTransportSettings Settings;
		Settings.Host = TEXT("localhost");
		Settings.AccessToken = TEXT("0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCD\r\n");
		Settings.CertificateFingerprint = ValidPin;
		TestFalse(TEXT("Reject malformed token header value before connecting"), Transport.Start(Settings, Error));
		TestEqual(TEXT("Injected token rejected during settings validation"), Transport.GetStatus(), FString(TEXT("Invalid settings")));
	}
	{
		FLiberaEditorTransport Transport;
		FLiberaEditorTransportSettings Settings;
		Settings.Host = TEXT("localhost");
		Settings.AccessToken = ValidToken;
		Settings.CertificateFingerprint = TEXT("0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEG");
		TestFalse(TEXT("Reject malformed fingerprint before connecting"), Transport.Start(Settings, Error));
		TestEqual(TEXT("Malformed fingerprint rejected during settings validation"), Transport.GetStatus(), FString(TEXT("Invalid settings")));
	}

	std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> KeyContext(
		EVP_PKEY_CTX_new_id(EVP_PKEY_EC, nullptr),
		EVP_PKEY_CTX_free);
	TestTrue(TEXT("Create an ephemeral key generator"), KeyContext != nullptr);
	if (!KeyContext ||
		EVP_PKEY_keygen_init(KeyContext.get()) <= 0 ||
		EVP_PKEY_CTX_set_ec_paramgen_curve_nid(KeyContext.get(), NID_X9_62_prime256v1) <= 0)
	{
		AddError(TEXT("Could not initialize ephemeral certificate key generation."));
		return false;
	}

	EVP_PKEY* RawKey = nullptr;
	if (EVP_PKEY_keygen(KeyContext.get(), &RawKey) <= 0 || RawKey == nullptr)
	{
		AddError(TEXT("Could not generate an ephemeral certificate key."));
		return false;
	}
	std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> Key(RawKey, EVP_PKEY_free);

	std::unique_ptr<X509, decltype(&X509_free)> Certificate(X509_new(), X509_free);
	TestTrue(TEXT("Allocate an ephemeral certificate"), Certificate != nullptr);
	if (!Certificate ||
		X509_set_version(Certificate.get(), 2) != 1 ||
		ASN1_INTEGER_set(X509_get_serialNumber(Certificate.get()), 1) != 1 ||
		X509_gmtime_adj(X509_get_notBefore(Certificate.get()), -60) == nullptr ||
		X509_gmtime_adj(X509_get_notAfter(Certificate.get()), 3600) == nullptr ||
		X509_set_pubkey(Certificate.get(), Key.get()) != 1)
	{
		AddError(TEXT("Could not initialize an ephemeral certificate."));
		return false;
	}

	X509_NAME* Subject = X509_get_subject_name(Certificate.get());
	static const unsigned char CommonName[] = "libera-transport-test";
	if (Subject == nullptr ||
		X509_NAME_add_entry_by_txt(Subject, "CN", MBSTRING_ASC, CommonName, -1, -1, 0) != 1 ||
		X509_set_issuer_name(Certificate.get(), Subject) != 1 ||
		X509_sign(Certificate.get(), Key.get(), EVP_sha256()) <= 0)
	{
		AddError(TEXT("Could not sign an ephemeral certificate."));
		return false;
	}

	const int32 DerSize = i2d_X509(Certificate.get(), nullptr);
	TestTrue(TEXT("Serialize certificate DER"), DerSize > 0);
	if (DerSize <= 0)
	{
		return false;
	}

	std::vector<uint8_t> Der(static_cast<size_t>(DerSize));
	unsigned char* DerCursor = Der.data();
	if (i2d_X509(Certificate.get(), &DerCursor) != DerSize)
	{
		AddError(TEXT("Could not serialize certificate DER."));
		return false;
	}

	std::array<uint8, 32> CorrectFingerprint{};
	if (SHA256(Der.data(), Der.size(), CorrectFingerprint.data()) == nullptr)
	{
		AddError(TEXT("Could not hash certificate DER."));
		return false;
	}
	TestTrue(TEXT("Accept the exact certificate DER SHA-256 pin"),
		IsCertificatePinMatch(Certificate.get(), CorrectFingerprint));

	CorrectFingerprint[0] ^= 0x80;
	TestFalse(TEXT("Reject a different certificate pin"),
		IsCertificatePinMatch(Certificate.get(), CorrectFingerprint));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLiberaEditorTransportQueueTest,
	"Libera.Runtime.EditorTransport.ReceiveQueueBurst",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaEditorTransportQueueTest::RunTest(const FString&)
{
	auto transport = FLiberaEditorTransport{};
	auto& state = *transport.Impl;
	for (auto sequence = 0; sequence < 64; ++sequence)
	{
		auto message = TArray<uint8>{};
		message.SetNumZeroed(48);
		message[8] = static_cast<uint8>(sequence);
		if (!TestTrue(TEXT("A bounded startup/playback burst is retained"), state.enqueueReceived(MoveTemp(message))))
			return false;
	}
	auto overflow = TArray<uint8>{};
	overflow.SetNumZeroed(48);
	overflow[8] = 64;
	TestTrue(TEXT("A full queue suspends further socket reads"), state.updateReceivePaused() && state.ReceivePaused);
	TestFalse(TEXT("A full queue refuses an additional message without moving or dropping it"),
		state.enqueueReceived(MoveTemp(overflow)));
	TestEqual(TEXT("A refused message remains available for its producer"), overflow.Num(), 48);
	TestFalse(TEXT("Backpressure is not a connection failure"), state.Failed.load());
	auto expectedSequence = 0;
	for (auto sequence = 64; sequence < 256; ++sequence)
	{
		if (state.ReceivePaused)
		{
			for (auto drain = 0; drain < 8; ++drain)
			{
				auto message = TArray<uint8>{};
				if (!TestTrue(TEXT("The game-thread drain never waits for the producer"), transport.TryReceive(message)))
					return false;
				TestEqual(TEXT("Repeated backpressure cycles preserve sequence-chain order"),
					int32(message[8]), expectedSequence++);
			}
			TestTrue(TEXT("Draining resumes reads on the worker"), state.updateReceivePaused() && !state.ReceivePaused);
		}
		auto message = sequence == 64 ? MoveTemp(overflow) : TArray<uint8>{};
		message.SetNumZeroed(48);
		message[8] = static_cast<uint8>(sequence);
		if (!TestTrue(TEXT("A resumed producer retains its next ordered message"), state.enqueueReceived(MoveTemp(message))))
			return false;
		state.updateReceivePaused();
	}
	TestTrue(TEXT("The extended burst ends at bounded backpressure"), state.ReceivePaused);
	transport.Stop();
	TestTrue(TEXT("Cancellation releases paused reads instead of waiting for a game-thread drain"),
		state.updateReceivePaused() && !state.ReceivePaused);
	for (; expectedSequence < 256; ++expectedSequence)
	{
		auto message = TArray<uint8>{};
		if (!TestTrue(TEXT("Cancellation preserves already queued messages"), transport.TryReceive(message))) return false;
		TestEqual(TEXT("FIFO decoding never drops or coalesces sequence-chain entries"),
			int32(message[8]), expectedSequence);
	}
	auto empty = TArray<uint8>{};
	TestFalse(TEXT("The queue is empty after the complete ordered drain"), transport.TryReceive(empty));
	auto message = TArray<uint8>{};
	message.SetNumZeroed(48);
	TestTrue(TEXT("Draining releases capacity for another message"), state.enqueueReceived(MoveTemp(message)));
	TestTrue(TEXT("Remaining byte budget includes the occupied message"),
		state.hasReceiveCapacity(256ull * 1024ull * 1024ull - 48));
	TestFalse(TEXT("Byte budget still rejects an oversized incoming fragment"),
		state.hasReceiveCapacity(256ull * 1024ull * 1024ull - 47));

	auto budgetTransport = FLiberaEditorTransport{};
	auto& budgetState = *budgetTransport.Impl;
	budgetState.QueuedBytes = FLiberaEditorTransport::FImpl::MaxQueuedBytes - FLiberaEditorTransport::FImpl::MaxMessageBytes;
	TestFalse(TEXT("Reads remain enabled when a full incoming message still fits"), budgetState.updateReceivePaused());
	++budgetState.QueuedBytes;
	TestTrue(TEXT("Byte pressure pauses before accepting a first fragment"), budgetState.updateReceivePaused() && budgetState.ReceivePaused);
	TestFalse(TEXT("The reserved maximum message cannot exceed the total byte cap"),
		budgetState.hasReceiveCapacity(FLiberaEditorTransport::FImpl::MaxMessageBytes));
	--budgetState.QueuedBytes;
	TestTrue(TEXT("Releasing byte pressure resumes reads without allocating a huge test payload"),
		budgetState.updateReceivePaused() && !budgetState.ReceivePaused);
	budgetState.QueuedBytes = 0;
	return true;
}
#endif
