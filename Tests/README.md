# Tests

The .NET tests are one program: `dotnet run --project Tests -c Release -- --<name>` runs one test, and `Program.cs` lists
the names. The C++ tests are in [Core/tests](../Core/tests); each engine plugin has its own.

- [Fixtures](Fixtures): recorded results.
- [PastAssets](PastAssets): what every bundled sample must give, and projects that no sample is. Their recorded values change only with an intended change of behaviour.

`python Tools/Select-Tests.py` tells which tests your changes need.
