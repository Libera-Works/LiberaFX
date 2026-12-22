// #139: Live Game session and isolated spool endpoint in Core (liberafx/engine/Live/LbLiveGame.h), with a fake engine.
#include "liberafx/engine/Package/LbJson.h"
#include "liberafx/engine/Live/LbLiveGame.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#ifdef _WIN32
#include <share.h>
#endif

#define require(condition) \
    do { if (!(condition)) { std::fprintf(stderr, "failed: %s (line %d)\n", #condition, __LINE__); std::abort(); } } while (0)

using namespace liberafx;
using namespace liberafx::host;

namespace {

struct FakePlayback final : LiveGamePlayback {
    int* alive;
    bool ended = false, debugDraw;
    explicit FakePlayback(int* count, bool debug) : alive(count), debugDraw(debug) { ++*alive; }
    ~FakePlayback() override { --*alive; }
    auto finish(double) -> Result override { ended = true; return Result::Ok; }
    auto finished() const -> bool override { return ended; }
    auto renderCount() const -> std::uint32_t override { return 2; }
    void clearDebugDraw() override { debugDraw = false; }
};

struct FakeEngine final : LiveGameEngine {
    int alive = 0, commits = 0;
    bool fail = false;
    auto create(const std::uint8_t* bytes, std::size_t count, bool debugDraw, std::unique_ptr<LiveGamePlayback>& out,
        std::string& error) -> Result override
    {
        if (fail || !bytes || !count) {
            error = "fake failure";
            return Result::InvalidBinary;
        }
        out = std::make_unique<FakePlayback>(&alive, debugDraw);
        return Result::Ok;
    }
    void commit(LiveGamePlayback&) override { ++commits; }
};

void session()
{
    require(!LiveGameSession::create({0, 1, kLbLiveGameMaxPackageBytes}));
    require(!LiveGameSession::create({1, 1, 1}));
    auto live = LiveGameSession::create({2, 4, kLbLiveGameMaxPackageBytes * 2});
    require(live);
    auto engine = FakeEngine{};
    const std::uint8_t bytes[] = {1, 2, 3};
    auto request = RequestId{};
    require(live->submitCreate(bytes, 3, "first", request) == Result::Ok);
    auto completion = LiveGameCompletion{};
    require(live->takeCompletion(request, completion) == Result::NotReady);
    require(live->process(engine) == Result::Ok);
    require(live->takeCompletion(request, completion) == Result::Ok && completion.result == Result::Ok);
    require(live->takeCompletion(request, completion) == Result::InvalidHandle); // taken once
    const auto first = completion.instance;
    require(engine.alive == 1 && engine.commits == 1 && live->list().size() == 1 && live->list()[0].label == "first");
    require(live->find(first) && live->list()[0].renderCount == 2);

    // A failed create leaves nothing behind.
    engine.fail = true;
    require(live->submitCreate(bytes, 3, "broken", request) == Result::Ok && live->process(engine) == Result::Ok);
    require(live->takeCompletion(request, completion) == Result::Ok && completion.result == Result::InvalidBinary &&
        completion.error == "fake failure" && engine.alive == 1);
    engine.fail = false;

    // Replace needs a restartable package (these bytes are not one) and the Restart policy.
    require(live->submitReplace(first, bytes, 3, ReplacementPolicy::Restart, request) == Result::Ok);
    live->process(engine);
    require(live->takeCompletion(request, completion) == Result::Ok && completion.result == Result::UnsupportedBinary);

    // Natural end, then destroy: the generation moves on, so the old id no longer resolves.
    require(live->submitFinish(first, request) == Result::Ok);
    live->process(engine);
    require(live->takeCompletion(request, completion) == Result::Ok && live->list()[0].finished);
    require(live->submitDestroy(first, request) == Result::Ok);
    live->process(engine);
    require(live->takeCompletion(request, completion) == Result::Ok && completion.result == Result::Ok);
    require(engine.alive == 0 && !live->find(first));
    require(live->submitDestroy(first, request) == Result::Ok);
    live->process(engine);
    require(live->takeCompletion(request, completion) == Result::Ok && completion.result == Result::InvalidHandle);

    // Bounds: empty create, foreign session, request capacity.
    require(live->submitCreate(nullptr, 0, "", request) == Result::InvalidArgument);
    auto foreign = first;
    foreign.session.low ^= 1;
    require(live->submitDestroy(foreign, request) == Result::InvalidHandle);
    auto held = RequestId{};
    for (auto i = 0; i < 4; ++i) require(live->submitCreate(bytes, 3, "", held) == Result::Ok);
    require(live->submitCreate(bytes, 3, "", request) == Result::QueueRejected);
    live->process(engine);
    require(engine.alive == 2); // two slots; the other two creates found no free slot
    require(live->shutdown() == Result::Ok && engine.alive == 0);
    require(live->submitCreate(bytes, 3, "", request) == Result::NotReady);
}

auto readText(const std::filesystem::path& path) -> std::string
{
    auto file = std::ifstream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

void endpoint()
{
    auto device = std::random_device{};
    const auto root = std::filesystem::temp_directory_path() / ("liberafx-live-" + std::to_string(device()));
    std::filesystem::create_directories(root);
    auto engine = FakeEngine{};
    auto live = LiveGameSession::create();
    auto spool = LiveGameEndpoint{};
    require(spool.open("relative/path", "Test", *live, 7) == Result::InvalidArgument);
    const auto rootText = root.u8string();
    require(spool.open(std::string(rootText.begin(), rootText.end()), "My.Engine", *live, 7) == Result::Ok);
    const auto directory = std::filesystem::path(std::filesystem::u8path(spool.directory()));
    require(directory.filename().string().rfind("my.engine-", 0) == 0);
    auto descriptor = json::Value{};
    require(json::parse(readText(directory / "endpoint.json"), descriptor) && descriptor["engine"].string() == "My.Engine" &&
        descriptor["process"].integer() == 7 && descriptor["supportedUpdate"].string() == "restart-root-render-v1-v2");
    const auto session = std::string(descriptor["session"].string());

    auto send = [&](const std::string& body) {
        {
            auto file = std::ofstream(directory / "request.json.tmp", std::ios::binary);
            file << body;
        }
        std::filesystem::rename(directory / "request.json.tmp", directory / "request.json");
        for (auto frame = 0; frame < 4; ++frame) spool.pump(engine);
        auto response = json::Value{};
        require(json::parse(readText(directory / "response.json"), response));
        return response;
    };
    auto command = [&](int sequence, const std::string& rest) {
        return "{\"protocol\":1,\"session\":\"" + session + "\",\"sequence\":\"" + std::to_string(sequence) + "\"," + rest + "}";
    };

    auto response = send(command(1, "\"operation\":\"create\",\"packageBase64\":\"AQID\",\"label\":\"Fire\""));
    require(response["result"].string() == "Ok" && response["sequence"].string() == "1" &&
        response["instances"].size() == 1 && response["instances"].at(0)["label"].string() == "Fire");
    const auto target = std::string(response["target"].string());
    require(target.size() == 33 && engine.alive == 1);

    // Replay, wrong session, non-canonical Base64, unknown operation, bad target.
    require(send(command(1, "\"operation\":\"list\""))["result"].string() == "InvalidHandle");
    require(send("{\"protocol\":1,\"session\":\"00\",\"sequence\":\"9\",\"operation\":\"list\"}")["result"].string() ==
        "InvalidHandle");
    require(send(command(2, "\"operation\":\"create\",\"packageBase64\":\"AQI=\""))["result"].string() == "Ok");
    require(send(command(3, "\"operation\":\"create\",\"packageBase64\":\"AQJ=\""))["result"].string() == "InvalidArgument");
    require(send(command(4, "\"operation\":\"explode\""))["result"].string() == "InvalidArgument");
    require(send(command(5, "\"operation\":\"destroy\",\"target\":\"zz\""))["result"].string() == "InvalidHandle");
    require(send("not json")["result"].string() == "InvalidArgument");

#ifdef _WIN32
    // Another program has the new command open: refused to read (_SH_DENYRW), or only to delete (_SH_DENYNO). It is carried out
    // once, as soon as the file is free, and the answer is that of the command.
    for (const auto share : {_SH_DENYRW, _SH_DENYNO}) {
        const auto number = share == _SH_DENYRW ? 101 : 102;
        const auto before = readText(directory / "response.json");
        {
            auto file = std::ofstream(directory / "request.json", std::ios::binary);
            file << command(number, "\"operation\":\"list\"");
        }
        auto* held = _wfsopen((directory / "request.json").c_str(), L"rb", share);
        require(held);
        for (auto frame = 0; frame < 4; ++frame) spool.pump(engine);
        require(std::filesystem::exists(directory / "request.json") && readText(directory / "response.json") == before);
        std::fclose(held);
        for (auto frame = 0; frame < 4; ++frame) spool.pump(engine);
        require(!std::filesystem::exists(directory / "request.json"));
        require(json::parse(readText(directory / "response.json"), response) && response["result"].string() == "Ok" &&
            response["sequence"].string() == std::to_string(number));
    }
    // Somebody has the old answer open, as Python does: it cannot be replaced. The new one waits, no other command is taken
    // meanwhile, and it arrives once.
    const auto put = [&](const std::string& body) {
        auto file = std::ofstream(directory / "request.json", std::ios::binary);
        file << body;
    };
    const auto answer = [&]() -> std::string {
        require(json::parse(readText(directory / "response.json"), response));
        return std::string(response["sequence"].string());
    };
    const auto commits = engine.commits;
    auto* old = _wfsopen((directory / "response.json").c_str(), L"rb", _SH_DENYNO);
    require(old);
    put(command(103, "\"operation\":\"create\",\"packageBase64\":\"AQID\""));
    for (auto frame = 0; frame < 4; ++frame) spool.pump(engine);
    require(!std::filesystem::exists(directory / "request.json") && answer() == "102" && engine.alive == 3);
    put("not json");
    for (auto frame = 0; frame < 4; ++frame) spool.pump(engine);
    require(std::filesystem::exists(directory / "request.json") && answer() == "102" && engine.alive == 3);
    std::filesystem::remove(directory / "request.json");
    std::fclose(old);
    spool.pump(engine);
    require(answer() == "103" && response["result"].string() == "Ok" && spool.lastError().empty());
    const auto third = std::string(response["target"].string());
    std::filesystem::remove(directory / "response.json");
    for (auto frame = 0; frame < 4; ++frame) spool.pump(engine);
    require(!std::filesystem::exists(directory / "response.json"));
    require(engine.alive == 3 && engine.commits == commits + 1);
    require(send(command(104, "\"operation\":\"destroy\",\"target\":\"" + third + "\""))["result"].string() == "Ok");
    require(engine.alive == 2);
#endif

    // The debug transfer lease: once an owner attached, mutations need it.
    const auto owner = std::string(32, 'a');
    require(send(command(106, "\"operation\":\"debug-attach\",\"debugOwner\":\"" + owner + "\""))["result"].string() == "Ok");
    require(send(command(107, "\"operation\":\"end\",\"target\":\"" + target + "\""))["result"].string() == "InvalidHandle");
    response = send(command(108, "\"operation\":\"end\",\"target\":\"" + target + "\",\"debugOwner\":\"" + owner + "\""));
    require(response["result"].string() == "Ok" && response["instances"].at(0)["finished"].boolean());
    require(send(command(109, "\"operation\":\"debug-disconnect\",\"debugOwner\":\"" + std::string(32, 'b') + "\""))
        ["result"].string() == "InvalidHandle");
    require(send(command(110, "\"operation\":\"debug-disconnect\",\"debugOwner\":\"" + owner + "\""))["result"].string() ==
        "Ok");
    // After a disconnect the old owner cannot mutate: the editor reconnects explicitly.
    require(send(command(111, "\"operation\":\"destroy\",\"target\":\"" + target + "\",\"debugOwner\":\"" + owner + "\""))
        ["result"].string() == "InvalidHandle");
    const auto second = std::string(32, 'c');
    require(send(command(112, "\"operation\":\"debug-attach\",\"debugOwner\":\"" + second + "\""))["result"].string() == "Ok");
    require(send(command(113, "\"operation\":\"destroy\",\"target\":\"" + target + "\",\"debugOwner\":\"" + second + "\""))
        ["result"].string() == "Ok");
    require(engine.alive == 1);

#ifdef _WIN32
    // An answer that still waits when the session ends is dropped with it.
    old = _wfsopen((directory / "response.json").c_str(), L"rb", _SH_DENYNO);
    require(old);
    put(command(120, "\"operation\":\"list\""));
    for (auto frame = 0; frame < 2; ++frame) spool.pump(engine);
    require(answer() == "113");
#endif
    spool.close();
    require(!std::filesystem::exists(directory / "endpoint.json"));
#ifdef _WIN32
    std::fclose(old);
    require(spool.open(std::string(rootText.begin(), rootText.end()), "My.Engine", *live, 7) == Result::Ok);
    for (auto frame = 0; frame < 2; ++frame) spool.pump(engine);
    require(answer() == "113");
    spool.close();
#endif
    live->shutdown();
    auto error = std::error_code{};
    std::filesystem::remove_all(root, error);
}

} // namespace

int main()
{
    session();
    endpoint();
    std::puts("live game: session and spool endpoint");
    return 0;
}
