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

    // The debug transfer lease: once an owner attached, mutations need it.
    const auto owner = std::string(32, 'a');
    require(send(command(6, "\"operation\":\"debug-attach\",\"debugOwner\":\"" + owner + "\""))["result"].string() == "Ok");
    require(send(command(7, "\"operation\":\"end\",\"target\":\"" + target + "\""))["result"].string() == "InvalidHandle");
    response = send(command(8, "\"operation\":\"end\",\"target\":\"" + target + "\",\"debugOwner\":\"" + owner + "\""));
    require(response["result"].string() == "Ok" && response["instances"].at(0)["finished"].boolean());
    require(send(command(9, "\"operation\":\"debug-disconnect\",\"debugOwner\":\"" + std::string(32, 'b') + "\""))
        ["result"].string() == "InvalidHandle");
    require(send(command(10, "\"operation\":\"debug-disconnect\",\"debugOwner\":\"" + owner + "\""))["result"].string() ==
        "Ok");
    // After a disconnect the old owner cannot mutate: the editor reconnects explicitly.
    require(send(command(11, "\"operation\":\"destroy\",\"target\":\"" + target + "\",\"debugOwner\":\"" + owner + "\""))
        ["result"].string() == "InvalidHandle");
    const auto second = std::string(32, 'c');
    require(send(command(12, "\"operation\":\"debug-attach\",\"debugOwner\":\"" + second + "\""))["result"].string() == "Ok");
    require(send(command(13, "\"operation\":\"destroy\",\"target\":\"" + target + "\",\"debugOwner\":\"" + second + "\""))
        ["result"].string() == "Ok");
    require(engine.alive == 1);

    spool.close();
    require(!std::filesystem::exists(directory / "endpoint.json"));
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
