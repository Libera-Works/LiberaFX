# Core

The runtime (C++17): it plays a package in any engine. It knows no engine; [Plugins](../Plugins/README.md) call it.

- [include](include): the public headers. `liberafx/LbInterop.h` is the C interface, for everything that is not C++.
- [Source](Source): the implementation.
- [Shared](Shared): what every engine uses: shaders, written once and generated for each engine, and material parameters.
- [tests](tests), [examples](examples), [benchmarks](benchmarks): `examples` has a small host to start from.

To use LIBERA FX in your own engine, read [Custom engine](../docs/site/custom-engine.md).
