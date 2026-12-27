using LiberaFx.Converter.Cpu;
using LiberaFx.Models.Graph;

namespace LiberaFx.Tests;

/// <summary>#593: the number of a name. Core/tests/Math/NameIdTests.cpp has the same answers.</summary>
public static class NameIdTests
{
    private const string First = "8yn0iYCKYHlIj4-BwPqk", Second = "GReLUrM4wMqfg9yzV3KQ";

    public static void Run(Func<IReadOnlyList<string>, GraphSnapshot> withInputs)
    {
        (string Name, ulong Number)[] known =
        [
            ("", 0), ("a", 0xaf63dc4c8601ec8c), ("foobar", 0x85944171f73967e8), ("Speed", 0xe24130f1123560a0),
            ("\u8272", 0x8a50e21ba5d49f18), (First, 0x4eac0c95540867e4), (Second, 0x4eac0c95540867e4),
            ("gMPflVXtwGDXbIhP73TX", 0x8fcf3be2de898214), ("LtHf1prlU1bCeYZEdqWf", 0x8fcf3be2de898214)
        ];
        foreach (var (name, number) in known)
            Require(NameId.Of(name) == number, $"The number of '{name}' is 0x{NameId.Of(name):x16}.");
        Require(NameId.Hash([]) == 0xcbf29ce484222325, "The hash of no bytes is the start of FNV-1a.");
        Require(NameId.Collision(["a", First, "a"]) is null && NameId.Collision([First, "a", Second]) == (First, Second),
            "A name may come twice; two names with one number are found.");

        _ = VfxProgram.Compile(withInputs([First, "a"]));
        _ = VfxProgram.Compile(withInputs([Second, "a"]));
        try { _ = VfxProgram.Compile(withInputs([First, "a", Second])); }
        catch (InvalidDataException error)
        {
            Require(error.Message.Contains(First, StringComparison.Ordinal) && error.Message.Contains(Second, StringComparison.Ordinal),
                "The error must name both.");
            return;
        }
        throw new InvalidOperationException("Two names of one effect with the same number must not be exported.");
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new InvalidOperationException(message);
    }
}
