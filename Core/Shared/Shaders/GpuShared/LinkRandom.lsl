// #479 the random value of a link between two particles (docs/design/ribbon-materials.md, Between two joined particles), for the
// GPU and, in LbRandom.generated.h, for the CPU. After Random.lsl. No bindings. After a change run cmake -P Core/Source/Math/RandomCpp.cmake.
// Portable Libera shader source: see docs/design/shader-sdk.md.

// From the particles' own random values: whole numbers of 24 bits, exact in both directions. Which one is first makes no difference.
float LiberaLinkRandom(float first, float second)
{
    uint a = uint(first * 16777216.0);
    uint b = uint(second * 16777216.0);
    if (a == 0u && b == 0u) return 0.0; // points without random values
    return LiberaRandomUnit(a < b ? a : b, a < b ? b : a, 0x4c494e4bu);
}
