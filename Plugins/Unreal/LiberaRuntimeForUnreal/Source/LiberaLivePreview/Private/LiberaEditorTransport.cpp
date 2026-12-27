#include "LiberaEditorTransport.h"
#include "LiberaEditorTransportImpl.h"

FLiberaEditorTransport::FLiberaEditorTransport(LiberaLivePreviewHandle preview, uint64 socket)
	: Impl(MakeUnique<FImpl>(preview, socket))
{
}

FLiberaEditorTransport::~FLiberaEditorTransport()
{
	Close();
	if (Impl->Worker.joinable()) Impl->Worker.join();
}

bool FLiberaEditorTransport::Open(const FString& host, uint32 port, const char* path)
{
#if !LIBERA_WITH_EDITOR_TRANSPORT || !WITH_SSL
	(void)host; (void)port; (void)path;
	return false;
#else
	if (Impl->Worker.joinable() || port == 0 || port > MAX_uint16 || !FImpl::IsValidHost(host)) return false;
	Impl->Host = TCHAR_TO_UTF8(*host);
	Impl->Port = static_cast<uint16>(port);
	Impl->Path = path;
	Impl->Over.store(false);
	Impl->Worker = std::thread([State = Impl.Get()] { State->Run(); });
	return true;
#endif
}

void FLiberaEditorTransport::Close()
{
	if (!Impl->StopRequested.exchange(true)) Impl->CancelService();
}

bool FLiberaEditorTransport::IsOver() const { return Impl->Over.load(); }

uint64 FLiberaEditorTransport::GetSocket() const { return Impl->Socket; }

bool FLiberaEditorTransport::HasRoom(int32 bytes) const
{
	auto lock = std::lock_guard<std::mutex>(Impl->Mutex);
	return bytes > 0 && bytes <= FImpl::MaxTextBytes && Impl->SendQueue.size() < FImpl::MaxSendMessages &&
		Impl->SendBytes + bytes <= FImpl::MaxSendBytes;
}

bool FLiberaEditorTransport::Send(const char* text, uint64 length)
{
	{
		auto lock = std::lock_guard<std::mutex>(Impl->Mutex);
		if (length == 0 || length > FImpl::MaxTextBytes || Impl->SendQueue.size() >= 2 * FImpl::MaxSendMessages ||
			Impl->SendBytes + length > 2 * FImpl::MaxSendBytes) return false;
		Impl->SendQueue.emplace_back(text, static_cast<size_t>(length));
		Impl->SendBytes += static_cast<size_t>(length);
	}
	Impl->CancelService();
	return true;
}

void FLiberaEditorTransport::ReadOn()
{
	if (Impl->ReceivePaused.load()) Impl->CancelService();
}

#if WITH_DEV_AUTOMATION_TESTS && LIBERA_WITH_EDITOR_TRANSPORT && WITH_SSL
// The checks themselves are tested in Core (liberafx_preview_trust_tests, liberafx_preview_session_tests). Here: the socket shows the
// library the certificate of the handshake, and goes on only with what it says.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FLiberaEditorTransportValidationTest,
	"Libera.Runtime.EditorTransport.Validation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FLiberaEditorTransportValidationTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	for (const auto* host : {TEXT("localhost\r\nX-LiberaFx-Preview-Token: injected"), TEXT("localhost/path"), TEXT(""), TEXT(" localhost")})
		TestFalse(FString::Printf(TEXT("Refuse the host '%s' before connecting"), host), FLiberaEditorTransport(nullptr, 1).Open(host, 8766, "/"));
	TestFalse(TEXT("Refuse port 0"), FLiberaEditorTransport(nullptr, 1).Open(TEXT("localhost"), 0, "/"));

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
	if (!TestTrue(TEXT("Serialize certificate DER"), DerSize > 0)) return false;
	std::vector<uint8_t> Der(static_cast<size_t>(DerSize));
	unsigned char* DerCursor = Der.data();
	uint8 Digest[32] = {};
	if (i2d_X509(Certificate.get(), &DerCursor) != DerSize || SHA256(Der.data(), Der.size(), Digest) == nullptr)
	{
		AddError(TEXT("Could not hash certificate DER."));
		return false;
	}

	auto socket = uint64{};
	auto engine = LiberaLivePreviewEngine{};
	engine.structSize = sizeof(engine);
	engine.user = &socket;
	engine.open = [](void* user, uint64_t id, const char*, uint32_t, const char*, const char*) -> LiberaResult
	{
		*static_cast<uint64*>(user) = id;
		return LIBERA_OK;
	};
	engine.send = [](void*, uint64_t, const char*, uint64_t) -> LiberaResult { return LIBERA_OK; };
	engine.close = [](void*, uint64_t) {};
	engine.acceptPackage = [](void*, const uint8_t*, uint64_t, uint32_t, double, double, char*, uint64_t) -> LiberaResult { return LIBERA_NOT_READY; };
	engine.setPlayback = [](void*, uint32_t, double, double) -> LiberaResult { return LIBERA_NOT_READY; };
	engine.applyParameters = [](void*, const char*, uint64_t) -> LiberaResult { return LIBERA_NOT_READY; };
	engine.reset = [](void*) {};
	engine.ended = [](void*) {};
	engine.setInstances = [](void*, const double*, uint32_t) -> LiberaResult { return LIBERA_NOT_READY; };
	engine.setQuality = [](void*, int32_t) {};
	engine.setLodDistance = [](void*, double) {};
	engine.sendSignals = [](void*, const uint8_t*, uint32_t, double) {};
	auto settings = LiberaLivePreviewSettings{};
	settings.structSize = sizeof(settings);
	settings.engine = "Unreal";
	settings.previewCapability = "unrealPackagePreview";
	settings.maximumMessage = FLiberaEditorTransport::MaximumMessage;
	auto preview = LiberaLivePreviewHandle{};
	if (!TestEqual(TEXT("The library starts"), int32(libera_live_preview_create(&settings, &engine, &preview)), int32(LIBERA_OK))) return false;

	const auto token = FString::ChrN(64, TEXT('a'));
	const auto accepted = [&](const FString& fingerprint)
	{
		const auto text = FString::Printf(TEXT("{\"type\":\"liberafx_preview_connection\",\"version\":1,\"host\":\"127.0.0.1\",\"port\":8766,")
			TEXT("\"accessToken\":\"%s\",\"certificateFingerprint\":\"%s\"}"), *token, *fingerprint);
		const auto utf8 = FTCHARToUTF8(*text);
		TestEqual(TEXT("The invitation is valid"),
			int32(libera_live_preview_connect_invitation(preview, utf8.Get(), utf8.Length(), nullptr)), int32(LIBERA_OK));
		auto transport = FLiberaEditorTransport(preview, socket);
		const auto result = transport.Impl->AcceptCertificate(Certificate.get());
		TestEqual(TEXT("The access token comes only with it"), FString(transport.Impl->AccessToken), result ? token : FString{});
		return result;
	};
	TestTrue(TEXT("Accept the certificate of the invited editor"), accepted(BytesToHex(Digest, 32)));
	Digest[0] ^= 0x80;
	TestFalse(TEXT("Refuse any other certificate"), accepted(BytesToHex(Digest, 32)));
	TestFalse(TEXT("Refuse a handshake without one"), FLiberaEditorTransport(preview, socket).Impl->AcceptCertificate(nullptr));
	libera_live_preview_destroy(preview);
	return true;
}
#endif
