# Tests

The .NET tests are one program: `dotnet run --project Tests -c Release -- --<name>` runs one test, and `Program.cs` lists
the names. The C++ tests are in [Core/tests](../Core/tests); each engine plugin has its own.

- [Fixtures](Fixtures): recorded results.
- [PastAssets](PastAssets): projects saved by older versions. They must always open, so never edit them.

`python Tools/Select-Tests.py` tells which tests your changes need.
