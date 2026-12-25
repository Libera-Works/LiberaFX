using LiberaFx.Models.Graph;

namespace LiberaFx.Services.Samples;

// Helpers of the samples that play once: curves over the age, values of a material that are pins (exposed), one model at the owner.
public static partial class ParticleSamples
{
    // The effect plays once and ends after this time.
    private static Guid OneShot(Builder root, double seconds)
    {
        root.Add("LifeTime", "End of the effect", ("seconds", "float", seconds));
        return root.Add("InstanceAge", "Age (seconds)");
    }

    private static Guid AgeCurve(Builder root, Guid age, string name, params (double Second, double Value)[] keys)
    {
        var curve = root.AddCurve(name, new FCurveSnapshot([.. keys.Select(key => new FCurveKey(Guid.NewGuid(), key.Second, key.Value, 0, 0, CurveInterpolation.Linear))]));
        root.Wire(age, curve, "time", "value");
        return curve;
    }

    private static string MaterialPin(Guid material, Guid step, int value) => ProceduralResourceSchema.ScalarPort(ProceduralPixelGraph.StageId(material, step), value);

    private static void Show(Builder root, string name, Guid model, Guid material, Guid matrix)
    {
        root.Wire(root.Add(OwnerMatrixLowering.KindName, "Owner Matrix"), matrix, "parent", "value");
        var draw = root.AddChild(DirectDrawSchema.KindName, name, DirectDrawSchema.CreateModelChild(out var modelPin, out var materialPin));
        root.Wire(model, draw, modelPin, "value");
        root.Wire(material, draw, materialPin, "value");
        root.Wire(matrix, draw, "drawMatrix", "value");
    }

    // Makes one value of a step a pin of the material; the step's id says which.
    private static Guid Expose(ProceduralRecipe recipe, uint step, int value)
    {
        var made = recipe.Operations[step - 1];
        recipe.Operations[step - 1] = made with { Exposed = made.Exposed | (1u << value) };
        return made.Id;
    }
}
