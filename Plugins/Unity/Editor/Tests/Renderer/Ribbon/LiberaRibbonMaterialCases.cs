using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #341: a Procedural Material on a ribbon runs in the strip's pixels and reads the particles the ribbon joins, on CPU, GPU and
    /// Direct Draw ribbons: normalized age and Custom 0 change evenly between two particles, the random value is one per
    /// segment, a trail keeps the values its points were laid with, Particle Color is the strip's colour, and Tile shows U
    /// from 0 to 1 in every repeat. No texture is made for the material. Fixtures: Tests/MaterialParameterFixtures.Ribbons.cs.
    /// </summary>
    public static partial class LiberaMaterialParameterVerification
    {
        private static IEnumerable<Case> RibbonCases()
        {
            foreach (var urp in new[] { false, true })
                foreach (var package in new[] { "values-cpu-chain", "values-gpu-chain", "values-cpu-net", "values-gpu-net", "links-direct-net", "values-cpu-trail", "values-gpu-trail", "color-cpu-trail",
                    "color-gpu-trail", "tile-cpu-chain", "tile-gpu-chain", "tile-direct-ribbon",
                    "normal-cpu-chain", "normal-gpu-chain", "normalcamera-cpu-chain", "normalcamera-gpu-chain",
                    "bump-cpu-chain", "bump-gpu-chain", "bump-cpu-sprite", "bump-gpu-sprite", "bump-cpu-model", "bump-gpu-model",
                    "bumpmirror-cpu-chain", "bumpmirror-gpu-chain", "bumpowner-cpu-chain", "bumpowner-gpu-chain", "bumpfacing-cpu-chain", "bumpfacing-gpu-chain",
                    "bump-cpu-trail", "bump-gpu-trail", "bump-cpu-path", "bump-gpu-path",
                    "normalgiven-cpu-chain", "normalgiven-gpu-chain", "bumpgiven-cpu-chain", "bumpgiven-gpu-chain",
                    "bumpgivenmirror-cpu-chain", "bumpgivenmirror-gpu-chain",
                    "normalflip-cpu-chain", "normalflip-gpu-chain", "bumpflip-cpu-chain", "bumpflip-gpu-chain",
                    "twist-cpu-chain", "twist-gpu-chain", "twistvalues-cpu-chain", "twistvalues-gpu-chain" })
                    yield return new Case { name = (urp ? "URP, ribbon " : "Ribbon ") + package, package = package, shader = "Mesh", ribbon = true, urp = urp };
        }

        // Normal / 2 + 0.5: on the strip U runs down, from the oldest particle, and V along (0.8, 0, 0.6). U is to the right on the others, V down on a sprite and up on a Plane.
        private static readonly Vector3 BumpOnChain = new Vector3(.485f, .36f, .0203f), BumpFlipped = new Vector3(.9648f, .36f, .3803f), BumpFacing = new Vector3(.2f, .36f, .1253f), BumpOnTrail = new Vector3(.9648f, .64f, .3803f), BumpOnSprite = new Vector3(.64f, .8f, .8747f),
            BumpOnModel = new Vector3(.64f, .2f, .8747f);

        private static void VerifyRibbon(Case item, LiberaFxEffect[] components)
        {
            foreach (var component in components)
                foreach (var resource in component.RootRenderScopeForDiagnostics.ProceduralResourcesForDiagnostics)
                    Check(!resource.texture, item.name + ": no texture is made for the ribbon's material");
            if (item.package.StartsWith("color", StringComparison.Ordinal))
            {
                Pixels(item, 0, (at, color) => Near(color, 1, 1, 1));
                return;
            }
            if (item.package.StartsWith("normal", StringComparison.Ordinal))
            {
                // #490: Surface Normal / 2 + 0.5 on a strip that faces (0.6, 0, -0.8); the camera's Z looks at the viewer.
                var front = item.package.StartsWith("normalcamera", StringComparison.Ordinal) ? .9f : .1f;
                Pixels(item, 0, (at, color) => Math.Abs(color.r - .8f) < .005f && Math.Abs(color.g - .5f) < .005f && Math.Abs(color.b - front) < .005f);
                return;
            }
            if (item.package.StartsWith("bump", StringComparison.Ordinal))
            {
                // The same with a picture in the Normal slot that leans by (0.28, -0.6) along U and V. Sprites and models show it in the axes of the camera.
                var wanted = item.package.StartsWith("bumpflip", StringComparison.Ordinal) ? BumpFlipped : item.package.StartsWith("bumpfacing", StringComparison.Ordinal) ? BumpFacing
                    : item.package.EndsWith("sprite", StringComparison.Ordinal) ? BumpOnSprite : item.package.EndsWith("model", StringComparison.Ordinal) ? BumpOnModel
                    : item.package.EndsWith("trail", StringComparison.Ordinal) ? BumpOnTrail : BumpOnChain;
                Pixels(item, 0, (at, color) => Math.Abs(color.r - wanted.x) < .005f && Math.Abs(color.g - wanted.y) < .005f && Math.Abs(color.b - wanted.z) < .005f);
                return;
            }
            if (item.package.StartsWith("twist", StringComparison.Ordinal))
            {
                // #501: between two particles the normal turns evenly, also where the pieces of the strip share no vertices.
                Pixels(item, 0, (at, color) =>
                {
                    var index = Mathf.Clamp(Mathf.RoundToInt((at.x + 3) / 2), 0, places.Length - 1);
                    if (Math.Abs(at.x - places[index]) > .1f) return true; // elsewhere the strip is not at the depth of the particles
                    var birth = (CheckFrame + 1.5f - index * Younger) / 60 - at.y;
                    var lower = at.y - (Mathf.Ceil(birth) - birth);
                    var wanted = Vector3.Lerp(Twist(lower), Twist(lower + 1), at.y - lower).normalized;
                    return Math.Abs(color.r - wanted.x * .5f - .5f) < .01f && Math.Abs(color.g - .5f) < .005f && Math.Abs(color.b - wanted.z * .5f - .5f) < .01f;
                });
                return;
            }
            if (item.package.StartsWith("links", StringComparison.Ordinal))
            {
                // #479: Particle Seed on a net over a Point Set, one grey for each link.
                var greys = new Dictionary<int, int>();
                Pixels(item, 0, (at, color) =>
                {
                    var grey = Mathf.RoundToInt(color.g * 200);
                    greys[grey] = greys.TryGetValue(grey, out var seen) ? seen + 1 : 1;
                    return Math.Abs(color.r - color.g) < .005f && Math.Abs(color.g - color.b) < .005f;
                });
                var own = greys.Where(pair => pair.Value > 100).Select(pair => pair.Key).OrderBy(grey => grey).ToArray();
                Debug.Log(item.name + ": " + string.Join(", ", own) + " of 200");
                Check(own.Length >= 5, item.name + ": each link has a random value of its own (" + string.Join(", ", own) + ")");
                return;
            }
            if (item.package.StartsWith("tile", StringComparison.Ordinal))
            {
                Tiles(item);
                return;
            }
            var trail = item.package.EndsWith("trail", StringComparison.Ordinal);
            // The random value of each piece: a segment between two particles, or one particle's trail.
            var randoms = new Dictionary<(int, int), float>();
            Pixels(item, 0, (at, color) =>
            {
                var index = Mathf.Clamp(Mathf.RoundToInt((at.x + 3) / 2), 0, places.Length - 1);
                var birth = (CheckFrame + 1.5f - index * Younger) / 60 - at.y; // of the particle that is, or would be, at this height
                if (Math.Abs(color.r * 4 - at.y) > .03f) return false;
                if (trail ? Math.Abs(color.b * 10 - Mathf.Round(color.b * 10)) > .06f : Math.Abs(color.b * 10 - birth) > .06f) return false;
                var piece = trail ? Mathf.RoundToInt(color.b * 10) : Mathf.FloorToInt(birth);
                if (!trail && Math.Abs(birth - Mathf.Round(birth)) < .06f) return true; // at a particle: the one or the other segment
                if (!randoms.TryGetValue((index, piece), out var random)) randoms[(index, piece)] = random = color.g;
                return Math.Abs(color.g - random) < .002f;
            });
            Check(randoms.Values.Select(value => Mathf.RoundToInt(value * 500)).Distinct().Count() >= (trail ? 3 : 2),
                item.name + ": each segment has the random value of a particle (" + string.Join(", ", randoms.Values) + ")");
        }

        private static Vector3 Twist(float height) => new Vector3(.6f * height - .9f, 0, -.8f).normalized;

        // U in red, V in green. Every quarter of a metre, 16 pixels along the ribbon, has the whole range of U.
        private static void Tiles(Case item)
        {
            var along = new Dictionary<int, SortedDictionary<int, float>>(); // effect -> step along the ribbon -> U near its middle
            var direct = item.package.Contains("direct");
            Pixels(item, 0, (at, color) =>
            {
                var index = Mathf.Clamp(Mathf.RoundToInt((at.x - (direct ? .5f : 0) + 3) / 2), 0, places.Length - 1);
                var across = direct ? at.y : at.x - places[index];
                if (Math.Abs(across) < .02f)
                {
                    if (!along.TryGetValue(index, out var row)) along[index] = row = new SortedDictionary<int, float>();
                    row[Mathf.FloorToInt((direct ? at.x - places[index] : at.y) * 64)] = color.r;
                }
                return color.r > -.001f && color.r < 1.001f && color.g > -.001f && color.g < 1.001f && Math.Abs(color.b) < .005f;
            });
            foreach (var effect in along)
            {
                var values = effect.Value.Values.ToArray();
                var wraps = 0;
                var wrong = 0;
                for (var step = 1; step < values.Length; ++step)
                {
                    var change = Math.Abs(values[step] - values[step - 1]);
                    if (change > .5f) ++wraps;
                    else if (Math.Abs(change - 1 / 16f) > .005f) ++wrong;
                }
                Check(wraps >= values.Length / 16 - 1 && wraps >= 3 && wrong <= 1,
                    item.name + ": U repeats every 0.25 m (effect " + effect.Key + ": " + values.Length + " pixels, " + wraps + " repeats, " + wrong + " wrong steps)");
            }
        }
    }
}
