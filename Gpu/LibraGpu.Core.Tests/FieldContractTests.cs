using LibraGpu.Core;
using LibraGpu.Core.Fields;

internal static partial class Program
{
    private static void RunFieldContractTests()
    {
        var producer = Guid.NewGuid();
        FieldDescriptor Velocity() => FieldProviders.Describe(FieldProviders.Fluid2D[0], producer, "velocity");
        void Expect(FieldDescriptor field, string code) =>
            Check(FieldContract.Validate(field).Any(d => d.Code == code),
                $"Expected {code}, got {string.Join(',', FieldContract.Validate(field).Select(d => d.Code))}");

        Run("field contract accepts provider outputs", () =>
        {
            foreach (var output in FieldProviders.Fluid2D.Concat(FieldProviders.RibbonProximity))
                Check(FieldContract.Validate(FieldProviders.Describe(output, producer, output.OutputId)).Count == 0, output.OutputId);
            Check(Velocity().Backend == FieldBackend.Gpu && Velocity().Provider == new FieldProviderReference(producer, "Velocity"), "provider");
        });
        Run("field contract rejects semantic, unit and default mismatches", () =>
        {
            Expect(Velocity() with { ValueType = FieldValueType.Scalar }, "FieldUnitMismatch");
            Expect(Velocity() with { Unit = FieldUnit.Metres }, "FieldUnitMismatch");
            Expect(Velocity() with { Semantic = FieldSemantic.Direction, Unit = FieldUnit.None, ValueType = FieldValueType.Vector2 }, "FieldUnitMismatch");
            Expect(Velocity() with { Unit = (FieldUnit)42 }, "FieldEnumInvalid");
            Expect(Velocity() with { Id = Guid.Empty }, "FieldIdMissing");
            Expect(Velocity() with { Name = " " }, "FieldNameMissing");
            Expect(Velocity() with { Provider = null }, "FieldProviderMissing");
            Expect(Velocity() with { OutOfBounds = FieldOutOfBounds.Default }, "FieldDefaultMissing");
            Expect(Velocity() with { DefaultValue = [1, 2] }, "FieldDefaultInvalid");
            Expect(Velocity() with { DefaultValue = [1, double.NaN, 0] }, "FieldDefaultInvalid");
            Check(FieldContract.Validate(Velocity() with { OutOfBounds = FieldOutOfBounds.Default, DefaultValue = [0, 1, 0] }).Count == 0, "default ok");
        });
        Run("field sets reject duplicate ids and names", () =>
        {
            var a = Velocity();
            var codes = FieldContract.ValidateAll([a, a with { Name = "other" }, Velocity()]).Select(d => d.Code).ToList();
            Check(codes.Contains("FieldIdDuplicate") && codes.Contains("FieldNameDuplicate"), string.Join(',', codes));
        });
        Run("field enums match the native package values", () =>
        {
            Check((int)FieldSemantic.Influence == 7 && (int)FieldValueType.Vector4 == 4 && (int)FieldUnit.Kelvin == 4, "enum values");
            Check((int)FieldOutOfBounds.Default == 2 && (int)FieldTime.PreviousFrame == 1, "policy values");
        });
        Run("field descriptors round-trip through JSON", () =>
        {
            var field = Velocity() with { OutOfBounds = FieldOutOfBounds.Zero };
            var json = System.Text.Json.JsonSerializer.Serialize(field);
            var back = System.Text.Json.JsonSerializer.Deserialize<FieldDescriptor>(json)!;
            Check(back with { DefaultValue = null } == field with { DefaultValue = null } && !json.Contains("Sampling"), json);
        });
    }
}
