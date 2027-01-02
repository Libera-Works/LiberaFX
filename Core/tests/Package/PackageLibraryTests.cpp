// #215/#227 (docs/design/shared-libraries.md §3): a package's library block. Keys are checked against the content,
// every {"$library":"<key>"} in a JSON blob is replaced by its entry, references to no entry and unused entries are
// refused. With a fixture (particle-sprite/cpu-sequence.lfxp) the loader expands it and a corrupted key or payload is
// refused.
#include "PackageBlockText.h"
#include "../../Source/Package/LbPackageLibraries.h"
#include "liberafx/engine/Host/LbEffectPlan.h"
#include "liberafx/engine/Host/LbSpawnableHost.h"
#include "liberafx/engine/Package/LbLibraries.h"
#include "liberafx/engine/Renderer/LbDrawDescription.h"
#include "liberafx/engine/Package/LbSpawnablePackage.h"
#include "liberafx/engine/Gpu/LbGpuPayload.h"
#include "liberafx/engine/Procedural/LbVertexAnimation.h"
#include "../TestCheck.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#define require(...) LIBERAFX_CHECK(__VA_ARGS__)

namespace liberafx_package_library_tests {

using liberafx::package_libraries::Entry;

auto bytes(const std::string& text) -> std::vector<std::uint8_t> { return {text.begin(), text.end()}; }

auto entry(std::vector<std::uint8_t> payload, std::uint8_t kind) -> Entry
{
    auto result = Entry{kind, {}, std::move(payload)};
    auto hashed = std::vector<std::uint8_t>{result.kind};
    hashed.insert(hashed.end(), result.payload.begin(), result.payload.end());
    const auto hex = liberafx::gpu_payload::sha256Hex(hashed.data(), hashed.size());
    for (auto index = 0u; index < 16u; ++index)
        result.key[index] = static_cast<std::uint8_t>(std::stoul(hex.substr(index * 2, 2), nullptr, 16));
    return result;
}

auto entry(const std::vector<double>& numbers) -> Entry
{
    auto payload = std::vector<std::uint8_t>(numbers.size() * sizeof(double));
    std::memcpy(payload.data(), numbers.data(), payload.size());
    return entry(std::move(payload), liberafx::kLbPackageLibrarySpriteValues);
}

// An entry's key as a block's text has it.
auto reference(const Entry& item) -> std::string
{
    static const char* digits = "0123456789abcdef";
    auto text = std::string("\"");
    for (auto index = std::size_t{}; index < item.key.size(); ++index)
    {
        if (index == 4 || index == 6 || index == 8 || index == 10) text += '-';
        text += digits[item.key[index] >> 4];
        text += digits[item.key[index] & 15];
    }
    return text + '"';
}

// The block of a scope that only has a Vertex Animation, or sprites with these timelines.
auto animated(const Entry& frames) -> std::vector<std::uint8_t>
{
    return liberafx::blocks::test::drawBlock(R"({"proceduralResources":[{"nodeId":"11111111-1111-1111-1111-111111111111","kind":"VertexAnimation","animationFrames":)" +
        reference(frames) + "}]}");
}
auto sprites(const std::vector<std::string>& timelines) -> std::vector<std::uint8_t>
{
    auto list = std::string{};
    for (const auto& timeline : timelines)
        list += (list.empty() ? "" : ",") + std::string(R"({"nodeId":"11111111-1111-1111-1111-111111111111","spriteAnimation":{"partCount":1,)") + timeline + "}}";
    return liberafx::blocks::test::drawBlock("{\"cpuParticles\":[" + list + "]}");
}

auto read(const char* path) -> std::vector<std::uint8_t>
{
    auto file = std::ifstream(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
}

auto find(const std::vector<std::uint8_t>& data, const std::string& text) -> std::size_t
{
    for (auto index = std::size_t{}; index + text.size() <= data.size(); ++index)
        if (std::memcmp(text.data(), data.data() + index, text.size()) == 0) return index;
    return data.size();
}

// #351: the frames of a Vertex Animation: the reference stays, and the package gets them read, once for all packages that hold them.
void vertexAnimation()
{
    namespace animation = liberafx::vertex_animation;
    auto triangle = animation::Animation{};
    triangle.frames = 2;
    triangle.frameRate = 10;
    triangle.vertices.resize(3);
    triangle.indices = {0, 1, 2};
    LIBERAFX_CHECK(animation::setVertices(triangle, {0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 1, 0, 1, 0, 1, 1},
        {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1}) == liberafx::Result::Ok);
    auto file = std::vector<std::uint8_t>{};
    LIBERAFX_CHECK(animation::write(triangle, file) == liberafx::Result::Ok);
    const auto frames = entry(file, liberafx::kLbPackageLibraryVertexAnimation);
    const auto config = animated(frames);
    auto first = liberafx::SpawnablePackage{}, second = liberafx::SpawnablePackage{};
    first.rootRenderConfiguration = second.rootRenderConfiguration = config;
    LIBERAFX_CHECK(liberafx::package_libraries::expand({frames}, first) && liberafx::package_libraries::expand({frames}, second));
    LIBERAFX_CHECK(first.rootRenderConfiguration == config && first.vertexAnimations.size() == 1 && first.vertexAnimations[0].key == frames.key &&
        first.vertexAnimations[0].animation->frames == 2 && first.vertexAnimations[0].animation == second.vertexAnimations[0].animation);
    // Never used; damaged.
    auto unused = liberafx::SpawnablePackage{};
    unused.rootRenderConfiguration = liberafx::blocks::test::drawBlock("{}");
    LIBERAFX_CHECK(!liberafx::package_libraries::expand({frames}, unused));
    file.pop_back();
    const auto broken = entry(file, liberafx::kLbPackageLibraryVertexAnimation);
    auto damaged = liberafx::SpawnablePackage{};
    damaged.rootRenderConfiguration = animated(broken);
    LIBERAFX_CHECK(!liberafx::package_libraries::expand({broken}, damaged));
}

}

int main(int argc, char** argv)
{
    using namespace liberafx_package_library_tests;
    vertexAnimation();
    namespace libs = liberafx::package_libraries;
    const auto entries = std::vector<Entry>{entry(std::vector<double>{1, 2, 3}), entry(std::vector<double>{4})};
    require(libs::validEntries(entries));

    // Each sprite that names an entry gets its values, and another keeps its own.
    const auto named = [&](const Entry& item) { return R"("values":[],"library":)" + reference(item); };
    auto block = sprites({named(entries[0]), named(entries[1]), named(entries[0]), R"("values":[7])"});
    auto used = std::vector<bool>(entries.size(), false);
    require(libs::expandDraws(entries, block, used));
    require(block == sprites({R"("values":[1,2,3])", R"("values":[4])", R"("values":[1,2,3])", R"("values":[7])"}));
    require(used[0] && used[1]);

    // A reference to no entry, values beside a reference, a key that is not the content's, a repeated key.
    auto unknown = sprites({R"("values":[],"library":"00000000-0000-0000-0000-000000000001")"});
    require(!libs::expandDraws(entries, unknown, used));
    auto both = sprites({R"("values":[1],"library":)" + reference(entries[0])});
    require(!libs::expandDraws(entries, both, used));
    auto badKey = entries;
    badKey[1].key[0] ^= 1u;
    require(!libs::validEntries(badKey));
    auto repeated = std::vector<Entry>{entries[0], entries[0]};
    require(!libs::validEntries(repeated));

    // Every entry must be used somewhere in the package.
    auto package = liberafx::SpawnablePackage{};
    package.rootRenderConfiguration = sprites({named(entries[0])});
    require(!libs::expand(entries, package));
    package.rootRenderConfiguration = sprites({named(entries[0]), named(entries[1])});
    require(libs::expand(entries, package));

    // #215/#244: a soft library file (.lfxpts) registers its content by key (counted); a package naming it is missing it
    // until then.
    const auto points = std::vector<std::uint8_t>{0, 1, 2, 3, 4, 5};
    auto file = bytes("LFPT");
    auto u32 = [&](std::uint32_t value) { for (auto i = 0; i < 4; ++i) file.push_back(static_cast<std::uint8_t>(value >> (8 * i))); };
    auto text = [&](const std::string& value) {
        u32(static_cast<std::uint32_t>(value.size()));
        for (const auto c : value) file.push_back(static_cast<std::uint8_t>(c));
    };
    u32(1);
    for (auto i = 0; i < 16; ++i) file.push_back(static_cast<std::uint8_t>(0xa0 + i));
    text("Rocks");
    text("Surface");
    file.insert(file.end(), {2, 0, 0, 0});
    for (auto i = 0; i < 8; ++i) file.push_back(i == 0 ? 3 : 0);
    // Columns: Position (Float3), Size (Float).
    file.insert(file.end(), {2, 0, 3, 8});
    for (const auto c : std::string("Position")) file.push_back(static_cast<std::uint8_t>(c));
    file.insert(file.end(), {1, 4});
    for (const auto c : std::string("Size")) file.push_back(static_cast<std::uint8_t>(c));
    u32(static_cast<std::uint32_t>(points.size()));
    file.insert(file.end(), points.begin(), points.end());
    auto container = libs::Container{};
    require(libs::readContainer(file.data(), file.size(), container));
    require(container.name == "Rocks" && container.output == "Surface" && container.kind == 2 && container.revision == 3 &&
            container.payload == points && container.pointKind == liberafx::kLbLibraryPointKindPoints &&
            container.columns.size() == 2 && container.columns[1].name == "Size" && container.columns[1].width == 1);
    require(container.key == libs::key(2, points.data(), points.size()));
    auto truncated = file;
    truncated.pop_back();
    require(!libs::readContainer(truncated.data(), truncated.size(), container) ||
            container.key != libs::key(2, points.data(), points.size()));
    auto oldSignature = file;
    oldSignature[2] = 'X';
    require(!libs::readContainer(oldSignature.data(), oldSignature.size(), container));
    auto softPackage = liberafx::SpawnablePackage{};
    auto slot = liberafx::SpawnablePackageLibrarySlot{};
    slot.key = libs::key(2, points.data(), points.size());
    slot.output = "Surface";
    slot.pointKind = liberafx::kLbLibraryPointKindPoints;
    softPackage.softLibraries.push_back(slot);
    require(libs::missing(softPackage) == 1 && !libs::find(softPackage.softLibraries[0].key));
    auto registered = std::array<std::uint8_t, 16>{};
    require(libs::registerContainer(file.data(), file.size(), registered) && registered == softPackage.softLibraries[0].key);
    require(libs::registerContainer(file.data(), file.size(), registered));
    require(libs::missing(softPackage) == 0 && libs::find(registered) && *libs::find(registered) == points);
    require(libs::unregisterKey(registered) && libs::missing(softPackage) == 0); // counted: one registration left
    require(libs::unregisterKey(registered) && libs::missing(softPackage) == 1);
    require(!libs::unregisterKey(registered));
    // A hard entry held by a package serves the same key while the package lives.
    {
        const auto held = libs::hold(registered, points);
        require(libs::find(registered) == held && libs::missing(softPackage) == 0);
    }
    require(!libs::find(registered));
    // #244: a file fits a slot by output name and point kind (a curve source is kind 2), not by library or content.
    require(libs::readContainer(file.data(), file.size(), container));
    require(libs::compatibility(slot, container) == libs::Fit::Ok);
    auto renamed = slot;
    renamed.output = "Edge";
    require(libs::compatibility(renamed, container) == libs::Fit::Output);
    auto curve = slot;
    curve.pointKind = liberafx::kLbLibraryPointKindCurve;
    require(libs::compatibility(curve, container) == libs::Fit::PointKind);
    // The attribute columns the slot reads: the file must give each with the same width; extra columns are fine.
    auto reads = slot;
    reads.columns = {{"Size", 1}};
    auto lacking = liberafx::LibraryColumn{};
    require(libs::compatibility(reads, container, &lacking) == libs::Fit::Ok);
    reads.columns = {{"Position", 3}, {"Size", 3}};
    require(libs::compatibility(reads, container, &lacking) == libs::Fit::Attribute && lacking.name == "Size" && lacking.width == 3);
    reads.columns = {{"Heat", 1}};
    require(libs::compatibility(reads, container, &lacking) == libs::Fit::Attribute && lacking.name == "Heat");
    require(libs::pointKind({5, 0}) == liberafx::kLbLibraryPointKindCurve && libs::pointKind({0, 0}) == liberafx::kLbLibraryPointKindPoints);
    // A soft entry's payload is its slot; a malformed slot is refused.
    auto slotBytes = std::vector<std::uint8_t>{1, 0, 0, 0};
    for (auto i = 0; i < 16; ++i) slotBytes.push_back(static_cast<std::uint8_t>(i));
    auto slotText = [&](const std::string& value) {
        for (auto i = 0; i < 4; ++i) slotBytes.push_back(static_cast<std::uint8_t>(value.size() >> (8 * i)));
        slotBytes.insert(slotBytes.end(), value.begin(), value.end());
    };
    slotText("Rocks");
    slotText("Surface");
    slotBytes.insert(slotBytes.end(), {1, 0, 1, 4}); // one column (#356: two bytes for the number): its width and the length of its name
    for (const auto c : std::string("Size")) slotBytes.push_back(static_cast<std::uint8_t>(c));
    auto readBack = liberafx::SpawnablePackageLibrarySlot{};
    require(libs::readSlot(slotBytes.data(), slotBytes.size(), readBack) && readBack.name == "Rocks" && readBack.output == "Surface" &&
            readBack.pointKind == 1 && readBack.id[15] == 15 && readBack.columns.size() == 1 && readBack.columns[0].name == "Size");
    auto badSlot = slotBytes;
    badSlot[0] = 3;
    require(!libs::readSlot(badSlot.data(), badSlot.size(), readBack));
    badSlot = slotBytes;
    badSlot.push_back(0);
    require(!libs::readSlot(badSlot.data(), badSlot.size(), readBack));
    auto softEntry = Entry{liberafx::kLbPackageLibraryPointSet, slot.key, slotBytes, true};
    require(libs::validEntries({softEntry}));
    softEntry.payload = badSlot;
    require(!libs::validEntries({softEntry}));
    // A .lfxbundle: the effect first, then one library per slot, plain file names.
    auto bundle = bytes("LFXB");
    auto b32 = [&](std::uint32_t value) { for (auto i = 0; i < 4; ++i) bundle.push_back(static_cast<std::uint8_t>(value >> (8 * i))); };
    auto bundleEntry = [&](std::uint8_t kind, std::uint32_t entrySlot, const std::string& name, const std::vector<std::uint8_t>& data) {
        bundle.insert(bundle.end(), {kind, 0, 0, 0});
        b32(entrySlot);
        b32(static_cast<std::uint32_t>(name.size()));
        bundle.insert(bundle.end(), name.begin(), name.end());
        b32(static_cast<std::uint32_t>(data.size()));
        bundle.insert(bundle.end(), data.begin(), data.end());
    };
    b32(1);
    b32(2);
    bundleEntry(1, 0xFFFFFFFFu, "Fire.unreal.lfxp", {9, 9, 9});
    bundleEntry(2, 0, "Rocks.Surface.0123.lfxpts", file);
    auto files = std::vector<libs::BundleEntry>{};
    require(libs::readBundle(bundle.data(), bundle.size(), files) && files.size() == 2 && files[0].kind == 1 &&
            files[0].name == "Fire.unreal.lfxp" && files[0].size == 3 && bundle[files[0].offset] == 9 && files[1].slot == 0 &&
            files[1].size == file.size() && std::equal(file.begin(), file.end(), bundle.begin() + static_cast<std::ptrdiff_t>(files[1].offset)));
    auto trailing = bundle;
    trailing.push_back(0);
    require(!libs::readBundle(trailing.data(), trailing.size(), files));
    auto folder = bytes("LFXB");
    std::swap(bundle, folder);
    b32(1);
    b32(1);
    bundleEntry(1, 0xFFFFFFFFu, "../Fire.lfxp", {9});
    require(!libs::readBundle(bundle.data(), bundle.size(), files));

    if (argc >= 3) {
        // #244: bind the soft fixture's slot (gpu-point-set-library-soft.lfxp) to another library of the same output (a
        // sphere of radius 0.5): the package then names that file's key; a curve of the same output name does not fit.
        const auto directory = std::string(argv[2]);
        const auto softFixture = read((directory + "/gpu-point-set-library-soft.lfxp").c_str());
        const auto sphere = read((directory + "/gpu-point-set-library.lfxpts").c_str());
        const auto small = read((directory + "/gpu-point-set-library-small.lfxpts").c_str());
        const auto ring = read((directory + "/gpu-point-set-library-curve.lfxpts").c_str());
        require(!softFixture.empty() && !sphere.empty() && !small.empty() && !ring.empty());
        auto softLoaded = liberafx::SpawnablePackage{};
        require(liberafx::loadSpawnablePackage(softFixture.data(), softFixture.size(), softLoaded) == liberafx::Result::Ok);
        require(softLoaded.softLibraries.size() == 1 && softLoaded.softLibraries[0].output == "Sphere" &&
                softLoaded.softLibraries[0].pointKind == liberafx::kLbLibraryPointKindPoints);
        auto bound = std::vector<std::uint8_t>{};
        auto fit = libs::Fit::NotALibrary;
        require(libs::bind(softFixture.data(), softFixture.size(), 0, sphere.data(), sphere.size(), bound, fit) == liberafx::Result::Ok &&
                fit == libs::Fit::Ok && bound == softFixture);
        auto smallContainer = libs::Container{};
        require(libs::readContainer(small.data(), small.size(), smallContainer));
        require(libs::bind(softFixture.data(), softFixture.size(), 0, small.data(), small.size(), bound, fit) == liberafx::Result::Ok &&
                bound.size() == softFixture.size() && bound != softFixture);
        auto rebound = liberafx::SpawnablePackage{};
        require(liberafx::loadSpawnablePackage(bound.data(), bound.size(), rebound) == liberafx::Result::Ok &&
                rebound.softLibraries[0].key == smallContainer.key && liberafx::missingLibraries(rebound) == 1);
        auto smallKey = std::array<std::uint8_t, 16>{};
        require(libs::registerContainer(small.data(), small.size(), smallKey) && liberafx::missingLibraries(rebound) == 0 &&
                liberafx::missingLibraries(softLoaded) == 1);
        require(libs::unregisterKey(smallKey));
        require(libs::bind(softFixture.data(), softFixture.size(), 0, ring.data(), ring.size(), bound, fit) == liberafx::Result::InvalidArgument &&
                fit == libs::Fit::PointKind);
        require(libs::bind(softFixture.data(), softFixture.size(), 1, sphere.data(), sphere.size(), bound, fit) == liberafx::Result::InvalidArgument);
        require(liberafx::libraryFits(softLoaded.softLibraries[0], small.data(), small.size()) == liberafx::LibraryFit::Ok &&
                liberafx::libraryFits(softLoaded.softLibraries[0], ring.data(), ring.size()) == liberafx::LibraryFit::PointKind &&
                liberafx::libraryFits(softLoaded.softLibraries[0], softFixture.data(), softFixture.size()) == liberafx::LibraryFit::NotALibrary);
        // The attribute layout: the tangent effect reads Tangent, which frozen points do not store; the soft effect reads
        // Position and Normal only, so the frozen file fits it.
        const auto tangentEffect = read((directory + "/gpu-point-set-library-tangent.lfxp").c_str());
        const auto frozen = read((directory + "/gpu-point-set-library-frozen.lfxpts").c_str());
        require(!tangentEffect.empty() && !frozen.empty());
        auto lacking = liberafx::LibraryColumn{};
        require(libs::bind(tangentEffect.data(), tangentEffect.size(), 0, small.data(), small.size(), bound, fit, &lacking) ==
                    liberafx::Result::Ok && fit == libs::Fit::Ok);
        require(libs::bind(tangentEffect.data(), tangentEffect.size(), 0, frozen.data(), frozen.size(), bound, fit, &lacking) ==
                    liberafx::Result::InvalidArgument && fit == libs::Fit::Attribute && lacking.name == "Tangent" && lacking.width == 4);
        require(libs::bind(softFixture.data(), softFixture.size(), 0, frozen.data(), frozen.size(), bound, fit) == liberafx::Result::Ok);
        // #581: a library that cannot be loaded: the slot reads an empty Point Set, nothing is registered, and the effect plays.
        for (const auto& effect : {softFixture, tangentEffect}) {
            auto refused = std::unique_ptr<liberafx::SpawnableHost>{};
            auto unbound = liberafx::SpawnablePackage{};
            require(liberafx::loadSpawnablePackage(effect.data(), effect.size(), unbound) == liberafx::Result::Ok);
            require(liberafx::SpawnableHost::create(std::move(unbound), {}, refused) == liberafx::Result::NotReady);
            require(libs::bind(effect.data(), effect.size(), 0, nullptr, 0, bound, fit) == liberafx::Result::Ok &&
                    fit == libs::Fit::Ok && bound.size() == effect.size());
            auto without = liberafx::SpawnablePackage{};
            require(liberafx::loadSpawnablePackage(bound.data(), bound.size(), without) == liberafx::Result::Ok &&
                    without.softLibraries[0].key == libs::emptyKey(0) && liberafx::missingLibraries(without) == 0);
            auto playing = std::unique_ptr<liberafx::SpawnableHost>{};
            require(liberafx::SpawnableHost::create(std::move(without), {}, playing) == liberafx::Result::Ok);
            for (auto frame = 0; frame < 120; ++frame) require(playing->advance((frame + 1) / 60.0, 1.0 / 60.0) == liberafx::Result::Ok);
            // The library can still be bound afterwards.
            auto again = std::vector<std::uint8_t>{};
            require(libs::bind(bound.data(), bound.size(), 0, small.data(), small.size(), again, fit) == liberafx::Result::Ok);
        }
        // #589: a start binds to the plan that its asset holds: read once for the same libraries, and the same package as above.
        {
            auto& plans = liberafx::host::processEffectPlans();
            auto own = std::shared_ptr<const liberafx::host::EffectPlan>{}, first = own, second = own, other = own;
            require(plans.getImported(softFixture.data(), softFixture.size(), own) == liberafx::Result::Ok);
            auto slot = std::size_t{9};
            auto library = liberafx::BoundLibrary{small.data(), small.size(), smallKey};
            require(plans.bind(own, &library, 1, first, &slot) == liberafx::Result::NotReady && !first && slot == 0);
            require(libs::registerContainer(small.data(), small.size(), smallKey));
            const auto readings = liberafx::packageReadings();
            require(plans.bind(own, &library, 1, first) == liberafx::Result::Ok && plans.bind(own, &library, 1, second) == liberafx::Result::Ok);
            require(first && first == second && first != own && liberafx::packageReadings() == readings + 1);
            require(libs::bind(softFixture.data(), softFixture.size(), 0, small.data(), small.size(), bound, fit) == liberafx::Result::Ok &&
                    plans.bytes(*first) == bound && liberafx::missingLibraries(first->package()) == 0);
            const auto none = liberafx::BoundLibrary{};
            require(plans.bind(own, &none, 1, other) == liberafx::Result::Ok && other != first &&
                    other->package().softLibraries[0].key == libs::emptyKey(0));
            library.bytes = ring.data();
            library.size = ring.size();
            // The key of one that fits does not make another file fit.
            require(plans.bind(own, &library, 1, other, &slot) == liberafx::Result::InvalidArgument && !other && slot == 0);
            require(plans.bind(own, &none, 0, other) == liberafx::Result::InvalidArgument && plans.bind(nullptr, &none, 1, other) == liberafx::Result::InvalidArgument);
            // Nobody holds it: it goes, and comes again.
            first.reset();
            second.reset();
            library = {small.data(), small.size(), smallKey};
            const auto before = liberafx::packageReadings();
            require(plans.bind(own, &library, 1, first) == liberafx::Result::Ok && liberafx::packageReadings() == before + 1);
            require(libs::unregisterKey(smallKey));
        }
        // Two slots that change places keep one key each.
        {
            const auto a = libs::emptyKey(7), b = libs::emptyKey(8);
            auto both = std::vector<std::uint8_t>(a.begin(), a.end());
            both.insert(both.end(), b.begin(), b.end());
            const auto changed = libs::withKeys(both.data(), both.size(), {a, b}, {b, a});
            require(std::equal(b.begin(), b.end(), changed.begin()) && std::equal(a.begin(), a.end(), changed.begin() + 16));
        }
        require(libs::emptyKey(0) != libs::emptyKey(1));
        require(libs::bind(softFixture.data(), softFixture.size(), 1, nullptr, 0, bound, fit) == liberafx::Result::InvalidArgument);
        // The fixture bundle: the soft effect and the sphere for slot 0.
        const auto bundleFixture = read((directory + "/gpu-point-set-library-soft.lfxbundle").c_str());
        auto bundleFiles = std::vector<liberafx::BundleFile>{};
        require(liberafx::readBundle(bundleFixture.data(), bundleFixture.size(), bundleFiles) && bundleFiles.size() == 2 &&
                bundleFiles[0].name == "gpu-point-set-library-soft.lfxp" && bundleFiles[1].slot == 0 &&
                bundleFiles[1].name.size() > 7 && bundleFiles[1].name.substr(bundleFiles[1].name.size() - 7) == ".lfxpts" &&
                bundleFiles[1].size == sphere.size());
    }
    if (argc < 2) return 0;
    // The fixture: the compiler wrote the numbers of the timeline into the library; loading gives the render configuration back whole.
    const auto fixture = read(argv[1]);
    require(!fixture.empty());
    auto loaded = liberafx::SpawnablePackage{};
    require(liberafx::loadSpawnablePackage(fixture.data(), fixture.size(), loaded) == liberafx::Result::Ok);
    const auto render = liberafx::blocks::test::drawText(loaded.rootRenderConfiguration);
    require(render.find("\"library\":") == std::string::npos && render.find("\"spriteAnimation\":{\"version\":1") != std::string::npos);
    auto description = liberafx::draw::RenderDescription{};
    require(liberafx::draw::describeRender(loaded.rootRenderConfiguration.data(), loaded.rootRenderConfiguration.size(),
        description, false, nullptr) == liberafx::Result::Ok);
    require(!description.draws.empty() && description.draws[0].spriteAnimation.has_value());
    // A changed payload no longer matches its key; a changed key names no entry.
    const auto& values = description.draws[0].spriteAnimation->values;
    const auto payloadAt = find(fixture, std::string(reinterpret_cast<const char*>(values.data()), values.size() * sizeof(double)));
    require(payloadAt < fixture.size() && payloadAt >= 20);
    auto corrupted = fixture;
    corrupted[payloadAt] ^= 1u;
    require(liberafx::loadSpawnablePackage(corrupted.data(), corrupted.size(), loaded) == liberafx::Result::InvalidBinary);
    corrupted = fixture;
    corrupted[payloadAt - 20] ^= 1u;
    require(liberafx::loadSpawnablePackage(corrupted.data(), corrupted.size(), loaded) == liberafx::Result::InvalidBinary);
    return 0;
}
