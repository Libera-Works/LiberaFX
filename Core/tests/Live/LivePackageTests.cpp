#include "../../Source/Live/LbLivePackage.h"
#include "../TestCheck.h"
#include <fstream>
#include <iterator>
#include <string>
#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif

auto main(int argc, char** argv) -> int
{
#if defined(_MSC_VER) && defined(_DEBUG)
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
#endif
    LIBERAFX_CHECK(liberafx::host::validateLiveRestart(nullptr, 0) != liberafx::Result::Ok);
    if (argc != 2) return 77; // Explicit compiler fixtures required; never fabricate acceptance.
    auto read = [&](const char* name) {
        auto stream = std::ifstream(std::string(argv[1]) + "/" + name, std::ios::binary);
        LIBERAFX_CHECK(stream);
        return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(stream), {});
    };
    for (auto name : {"Live.before.lfxp", "Live.after.lfxp"}) {
        auto bytes = read(name);
        LIBERAFX_CHECK(liberafx::host::validateLiveRestart(bytes.data(), bytes.size()) == liberafx::Result::Ok);
        bytes.resize(bytes.size() / 2);
        LIBERAFX_CHECK(liberafx::host::validateLiveRestart(bytes.data(), bytes.size()) != liberafx::Result::Ok);
    }
    auto bytes = read("Live.unsupported.lfxp");
    LIBERAFX_CHECK(liberafx::host::validateLiveRestart(bytes.data(), bytes.size()) == liberafx::Result::UnsupportedBinary);
}
