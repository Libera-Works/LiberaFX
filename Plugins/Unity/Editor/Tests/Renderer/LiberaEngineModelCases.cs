using System;
using System.Collections.Generic;
using System.Linq;
using System.Reflection;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #380 a Procedural Material on an Engine Model (Tests/MaterialParameterFixtures.EngineModels.cs): a standing square of one metre with two slots and black
    /// vertex colours shows (U, V, 0.5), U = 0 at its left and V = 0 at its top as in the other engines, on the GPU chain and on the CPU path. Unity's own V
    /// grows up. The model's own material is not bound: the effect must not ask for it.
    /// </summary>
    public static partial class LiberaMaterialParameterVerification
    {
        private const string TwoSlotsIdentity = "/Game/LiberaTests/SM_TwoSlots";

        private static IEnumerable<Case> EngineModelCases()
        {
            foreach (var (what, chain, route, used) in new[] { ("", true, "expanded", false), (" on the CPU path", false, "cpu", false), (" with UV channel 6", true, "cpu", true) })
                yield return new Case { name = "engine-cpu-uv" + what, package = "engine-cpu-uv", world = World.Pair, square = true, gpuChain = chain, route = route, secondUv = used };
            yield return new Case { name = "engine-cpu-uv without UVs", package = "engine-cpu-uv", world = World.Pair, square = true, noUv = true, route = "expanded" };
            foreach (var bare in new[] { false, true })
                yield return new Case { name = "engine-gpu-uv" + (bare ? " without UVs" : ""), package = "engine-gpu-uv", world = World.Pair, square = true, noUv = bare };
            yield return new Case { name = "engine-gpu-values", package = "engine-gpu-values", square = true, values = true };
            yield return new Case { name = "engine-direct-uv", package = "engine-direct-uv", world = World.Pair, square = true };
            yield return new Case { name = "engine-cpu-values", package = "engine-cpu-values", square = true, values = true, route = "expanded" };
            yield return new Case { name = "engine-cpu-values on the CPU path", package = "engine-cpu-values", square = true, values = true, gpuChain = false, route = "cpu" };
        }

        // It faces the camera, which looks along +Z. Each half has its own four vertices and its own slot.
        private static Mesh TwoSlots(bool uvs)
        {
            var mesh = new Mesh { name = "TwoSlots", subMeshCount = 2 };
            float[] xs = { -.5f, 0, 0, .5f };
            mesh.vertices = Enumerable.Range(0, 8).Select(index => new Vector3(xs[index / 2], index % 2 - .5f, 0)).ToArray();
            mesh.normals = Enumerable.Repeat(Vector3.back, 8).ToArray();
            mesh.colors = Enumerable.Repeat(Color.black, 8).ToArray();
            if (uvs) mesh.uv = Enumerable.Range(0, 8).Select(index => new Vector2(xs[index / 2] + .5f, index % 2)).ToArray(); // Unity's V grows up
            for (var half = 0; half < 2; ++half) mesh.SetTriangles(new[] { 0, 1, 3, 0, 3, 2 }.Select(index => index + 4 * half).ToArray(), half);
            owned.Add(mesh);
            return mesh;
        }

        private static void BeginSquare(Case item)
        {
            var mesh = TwoSlots(!item.noUv);
            if (item.secondUv) mesh.SetUVs(LiberaFxMaterialParameters.RowChannel, new Vector2[mesh.vertexCount]);
            var bindings = Bindings(item.package, mesh, null);
            typeof(LiberaFxUnityBindingAsset).GetField("renderAssets", BindingFlags.NonPublic | BindingFlags.Instance)
                .SetValue(bindings, new[] { new LiberaFxUnityRenderAssetBinding { assetIdentity = TwoSlotsIdentity, mesh = mesh } });
            start = index => Play(item.package, bindings, new Vector3(places[index], 0, 0));
            if (item.world != World.Pair) start(0);
        }

        private static void VerifySquareRoute(Case item)
        {
            if (item.package.StartsWith("engine-gpu", StringComparison.Ordinal)) return; // one route
            foreach (var effect in effects)
            {
                var renderer = effect.GetComponent<LiberaFxEffect>().RootRenderScopeForDiagnostics.CpuRenderersForDiagnostics.Single().Model;
                if (item.route != null) Check(renderer.Route == item.route, item.name + ": route " + renderer.Route + " (" + renderer.CpuReason + ")");
                Check(renderer.Materials.Count == 2 && renderer.Materials[0] == renderer.Materials[1], item.name + ": one material on both slots");
            }
        }

        private static void VerifySquare(Case item)
        {
            VerifySquareRoute(item);
            var picture = WorldPicture(item.name);
            var direct = item.package == "engine-direct-uv";
            int drawn = 0, wrong = 0, halves = 0;
            var first = "";
            var seen = new HashSet<Color>();
            for (var y = 0; y < Size; ++y)
                for (var x = 0; x < Size; ++x)
                {
                    var color = picture[y * Size + x];
                    if (color.a < .5f) continue;
                    ++drawn;
                    var u = Mathf.Repeat((x + .5f) / 64 - .5f, 1); // the squares stand 2 m apart, at -3, -1, 1 and 3 m
                    // Direct Draw: the middle at 0 m. The particles: at 0.75 and 1.75 m, on the GPU at 2.75 m too: its first is born at 0 s, not at 1 s.
                    var v = Mathf.Repeat((direct ? .5f : 1.25f) - ((y + .5f) / 64 - 1), 1);
                    if (u >= .5f) ++halves;
                    if (item.noUv) { seen.Add(color); continue; }
                    if (v < .06f || v > .94f || Math.Abs(color.r - u) < .02f && Math.Abs(color.g - v) < .05f && Math.Abs(color.b - .5f) < .01f) continue;
                    if (wrong++ == 0) first = color + " where (" + u + ", " + v + ", 0.5) belongs";
                }
            var squares = direct ? 4 : item.package == "engine-gpu-uv" ? 12 : 8;
            report += item.name + ": " + drawn + " pixels, " + halves + " of the right half, " + wrong + " wrong " + first + (item.noUv ? " colours " + string.Join(" ", seen.Take(4)) : "") + "\n";
            Check(drawn > squares * 64 * 64 * .95f && drawn < squares * 64 * 64 * 1.05f, item.name + ": the squares draw whole (" + drawn + " pixels)");
            Check(Math.Abs(halves * 2 - drawn) < drawn * .05f, item.name + ": both slots draw (" + halves + " of " + drawn + ")");
            Check(wrong == 0, item.name + ": " + wrong + " wrong pixels, the first " + first);
            if (item.noUv) Check(seen.Count == 1, item.name + ": one colour without UVs (" + seen.Count + ")");
        }
    }
}
