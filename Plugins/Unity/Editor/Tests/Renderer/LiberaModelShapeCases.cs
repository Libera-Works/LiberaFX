using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #192 a Procedural Model that starts from the engine's cube is drawn, with its outside outside: three copies, twisted
    /// (Tests/MaterialParameterFixtures.ModelShapes.cs). A red plane goes through the middle of the towers; two thirds of their green stays.
    /// </summary>
    public static partial class LiberaMaterialParameterVerification
    {
        private static IEnumerable<Case> TowerCases()
        {
            foreach (var renderer in new[] { "cpu", "direct", "gpu" }) // World.Pair: see LiveCases
                yield return new Case { name = "shape-model-" + renderer, package = "shape-model-" + renderer, world = World.Pair, tower = true };
        }

        private static void BeginTower(Case item)
        {
            Plane(4, SurfaceMaterial("Mesh", new Color(.5f, 0, 0, 1), BlendMode.One, BlendMode.Zero, true, (int)RenderQueue.Geometry, CullMode.Off));
            var bindings = Bindings(item.package, Cube(false), null);
            start = index => Play(item.package, bindings, new Vector3(places[index], 0, 0));
        }

        private static void VerifyTower(Case item)
        {
            int Green(string name) => WorldPicture(name).Count(color => color.g > .25f && color.r < .25f);
            var whole = Green(item.name + "-whole");
            effects[0].transform.position = new Vector3(0, 3, 0); // the plane
            var near = Green(item.name);
            report += item.name + ": " + whole + " green pixels, " + near + " with the plane through the middle\n";
            // Four towers of three cubes, each at least a metre wide: 64 pixels a metre.
            Check(whole > 4 * 3 * 64 * 64, item.name + ": the towers draw (" + whole + " pixels)");
            Check(near * 3 > whole * 2, item.name + ": their near half is in front of the plane (" + near + " of " + whole + ")");
        }
    }
}
