using System;
using System.IO;
using System.Linq;
using System.Threading.Tasks;
using UnityEditor;
using UnityEngine;
using UnityEngine.Rendering;
#if LIBERA_UNITY_SPLINES
using Unity.Mathematics;
using UnityEngine.Splines;
#endif

namespace LiberaFx.Unity.Editor
{
    public static class LiberaProceduralVerification
    {
        // #192: a fixed and a connected model, particles on a model's points drawn as models, and a model with branches
        // (Merge, Copy to Points), also with the points of a Point Set.
        private static readonly string[] Samples = { "Slash", "Shockwave", "Beam", "FixedModel", "ConnectedModel", "PointModels", "Petals", "PointSetPetals", "Tornado", "Vine", "EnergyBall" };
        // #192: a model on the points of a spline that the game adds after Play, drawn by the CPU and by the GPU.
        private static readonly string[] SplineSamples = { "SplinePetals", "GpuSplinePetals" };
        // #192: five Sweeps in one model; the mesh has the vertices of Core.
        // SplineBeam is one Sweep that follows a spline, which moves while it plays.
        private static readonly string[] SweepSamples = { "SweepShapes", SplineBeam };
        private const string SplineBeam = "SplineBeam";
        // #348: for each kind of tile a material and a baked texture that compare the cell values of tiles with those of Core: green where they are the same, red
        // where not (Tests/TileCellFixture.cs).
        // LineDistances (#405): the same for the distances to lines, in a baked texture (Tests/LineDistanceFixture.cs).
        private static readonly string[] TileCells = { "LineDistances", "TileCellsHexagons", "TileCellsBricks", "TileCellsTriangles", "TileCellsRhombuses", "TileCellsSphere", "PictureMathsNumbers" };
        // #410: a ball that is red where Fresnel is above 0.4. How much of it is red follows from the camera (Tests/FresnelFixture.cs).
        private const string FresnelBall = "FresnelBall";
        // #356: green everywhere while the material reads the right picture from each of 5 or 12 textures.
        private static readonly string[] AngleBalls = { FresnelBall, "TexturesBall5", "TexturesBall12" };
        // #490: the same ball, red, green and blue where the X, Y and Z of its normal in the axes of the world are above 0.3.
        // The second one has the axes of the camera: right and up in the picture, and towards the viewer.
        private static readonly string[] NormalBalls = { "SurfaceNormalBall", "SurfaceNormalBallCamera", "BentNormalBall", "BentNormalBallWorld" };
        // The colour that a pixel must have follows from where its ray meets the ball. Pixels at the rim, and those near 0.3, are left out.
        // The last two have a wire in the Normal slot of their material: a picture that leans by (0.6, 0.3) along U and V, and a direction in the world, the
        // surface's own normal as (y, z, x). A normal that would point away from the camera stops at the rim.
        private static Vector3 Bent(string name, Vector3 own, Vector3 place, Transform owner, Vector3 along)
        {
            var bent = new Vector3(own.y, own.z, own.x);
            if (name == NormalBalls[2])
            {
                // The ways of U and V on the ball that Core makes, at this place in the owner's own axes.
                var u = owner.TransformVector(new Vector3(-place.z, 0, place.x)).normalized;
                var v = owner.TransformVector(Vector3.up - place * place.y).normalized;
                bent = own * .7416f + u * .6f + v * .3f;
            }
            var away = Vector3.Dot(bent, -along);
            if (away < 0) bent += along * away;
            return bent.magnitude < .15f ? Vector3.zero : bent.normalized; // looks straight away: every way to the rim is as good
        }
        private static void CheckNormals(Transform owner, Camera camera, Color32[] pixels, int width, int height, string name, string view)
        {
            var (right, wrong) = (0, 0);
            for (var y = 0; y < height; y += 2)
                for (var x = 0; x < width; x += 2)
                {
                    var ray = camera.ViewportPointToRay(new Vector3((x + .5f) / width, (y + .5f) / height));
                    var middle = Vector3.Dot(ray.origin, ray.direction);
                    var inside = ray.origin.magnitude < .5f;
                    var root = middle * middle - ray.origin.sqrMagnitude + 1;
                    if (root < .05f) continue;
                    var normal = ray.origin + ray.direction * (-middle + (inside ? 1 : -1) * Mathf.Sqrt(root));
                    var place = owner.InverseTransformPoint(normal);
                    if (inside) normal = -normal;
                    if (name.StartsWith("Bent", StringComparison.Ordinal))
                    {
                        if (Math.Abs(place.y) > .9f) continue; // U has no way at the poles
                        normal = Bent(name, normal, place, owner, ray.direction);
                        if (normal == Vector3.zero) continue;
                    }
                    if (name == NormalBalls[1]) normal = Vector3.Scale(camera.transform.InverseTransformDirection(normal), new Vector3(1, 1, -1));
                    if (Enumerable.Range(0, 3).Any(axis => Math.Abs(normal[axis] - .3f) < .04f)) continue;
                    var c = pixels[y * width + x];
                    if (c.r > 100 == normal.x > .3f && c.g > 100 == normal.y > .3f && c.b > 100 == normal.z > .3f) ++right; else ++wrong;
                }
            Debug.Log("LIBERAFX " + name + " " + view + " right " + right + " wrong " + wrong);
            Require(right > 1000 && wrong == 0, name + ", " + view + ": " + wrong + " of " + (right + wrong) + " pixels have another direction.");
        }
        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
        public static void Run() => Verify(false);
        /// <summary>The same in URP.</summary>
        public static void RunUrp() => Verify(true);
        private static async void Verify(bool urp)
        {
            var exit = 0;
            var (project, quality) = (GraphicsSettings.defaultRenderPipeline, QualitySettings.renderPipeline);
            GameObject owner = null, cameraObject = null;
            RenderTexture target = null; Texture2D image = null;
            try
            {
                var fixtures = Environment.GetEnvironmentVariable("LIBERAFX_PROCEDURAL_FIXTURES");
                var output = Environment.GetEnvironmentVariable("LIBERAFX_PROCEDURAL_OUTPUT");
                Require(Path.IsPathRooted(fixtures) && Path.IsPathRooted(output), "Absolute fixture/output paths required.");
                Directory.CreateDirectory(output);
                Require(SystemInfo.graphicsDeviceType == GraphicsDeviceType.Direct3D11, "Expected a real D3D11 graphics device.");
                if (urp)
                {
                    var pipeline = LiberaVisualScene.CreateUrp(out var note);
                    Require(pipeline, "URP: " + note);
                    LiberaVisualScene.UsePipeline(pipeline);
                }
                var compute = Resources.Load<ComputeShader>("LiberaProcedural");
                Require(compute && ShaderUtil.GetComputeShaderMessages(compute).All(m => m.severity.ToString() != "Error"), "Procedural compute failed.");
                var shader = Resources.Load<Shader>("LiberaProcedural");
                Require(shader && !ShaderUtil.ShaderHasError(shader), "Procedural draw shader failed.");
                LiberaFxProceduralCacheVerification.Run(fixtures);
                LiberaPixelFormsVerification.Run(Shader.Find("Hidden/LiberaFx/Verification/PixelForms"));
                Directory.CreateDirectory("Assets/ProceduralFixtures");
                foreach (var name in Samples.Concat(SplineSamples).Concat(SweepSamples).Concat(TileCells).Concat(AngleBalls).Concat(NormalBalls))
                    File.Copy(Path.Combine(fixtures, name + ".lfxp"), "Assets/ProceduralFixtures/" + name + ".lfxp", true);
                AssetDatabase.Refresh(ImportAssetOptions.ForceSynchronousImport);
                cameraObject = new GameObject("Procedural verification camera") { tag = "MainCamera" };
                var camera = cameraObject.AddComponent<Camera>(); camera.transform.position = new Vector3(4, 3, 6);
                camera.transform.LookAt(new Vector3(0, .8f, 0)); camera.orthographic = true; camera.orthographicSize = 2.5f;
                camera.clearFlags = CameraClearFlags.SolidColor; camera.backgroundColor = Color.black;
                camera.allowMSAA = false; // whatever the quality of the project: the edges are compared by pixel
                camera.cullingMask = 1 << 8; camera.nearClipPlane = .01f; camera.farClipPlane = 100;
                target = new RenderTexture(320, 240, 24, RenderTextureFormat.ARGB32) { antiAliasing = 1 }; target.Create(); camera.targetTexture = target;
                image = new Texture2D(320, 240, TextureFormat.RGBA32, false);
                foreach (var name in Samples)
                {
                    var package = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>("Assets/ProceduralFixtures/" + name + ".lfxp");
                    Require(package, "Package importer did not produce a compiled asset.");
                    owner = new GameObject("Procedural " + name) { layer = 8 }; owner.SetActive(false);
                    var player = owner.AddComponent<LiberaFxEffect>();
                    Require(player.ConfigureForSession(package, null, true) == NativeResult.Ok, "Configure failed.");
                    owner.SetActive(true);
                    Require(player.Play() == NativeResult.Ok, "Play: " + player.LastError);
                    Require(player.AdvancePreview(.1) == NativeResult.Ok, "Advance: " + player.LastError);
                    await NextFrame();
                    var first = Capture(camera, target, image);
                    Require(first.Count(c => c.r > 2 || c.g > 2 || c.b > 2) > 20, name + " produced no visible pixels.");
                    File.WriteAllBytes(Path.Combine(output, name + "-first.png"), image.EncodeToPNG());
                    LiberaTestCapture.Save(image, name);
                    Require(player.AdvancePreview(.6) == NativeResult.Ok, "Animation: " + player.LastError);
                    await NextFrame();
                    var second = Capture(camera, target, image);
                    Require(first.Where((c, i) => !c.Equals(second[i])).Any(), name + " did not animate.");
                    File.WriteAllBytes(Path.Combine(output, name + "-animated.png"), image.EncodeToPNG());
                    LiberaTestCapture.Save(image, name);
                    Require(player.Stop() == NativeResult.Ok, "Stop failed."); await NextFrame();
                    Require(Capture(camera, target, image).All(c => c.r <= 2 && c.g <= 2 && c.b <= 2), "Stopped producer left visible draw pixels.");
                    UnityEngine.Object.DestroyImmediate(owner); owner = null;
                }
                foreach (var name in SplineSamples)
                {
                    owner = new GameObject("Procedural " + name) { layer = 8 };
                    await AppearsWithItsPoints(owner, name, camera, target, image, output);
                    UnityEngine.Object.DestroyImmediate(owner); owner = null;
                }
                foreach (var name in SweepSamples)
                {
                    owner = new GameObject("Procedural " + name) { layer = 8 };
                    await HasCoreVertices(owner, name, Path.Combine(fixtures, name), camera, target, image, output);
                    UnityEngine.Object.DestroyImmediate(owner); owner = null;
                }
                foreach (var name in TileCells)
                {
                    owner = new GameObject("Procedural " + name) { layer = 8 }; owner.SetActive(false);
                    var player = owner.AddComponent<LiberaFxEffect>();
                    var package = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>("Assets/ProceduralFixtures/" + name + ".lfxp");
                    Require(package && player.ConfigureForSession(package, null, true) == NativeResult.Ok, "Configure failed.");
                    owner.SetActive(true);
                    Require(player.Play() == NativeResult.Ok && player.AdvancePreview(.1) == NativeResult.Ok, name + ": " + player.LastError);
                    await NextFrame();
                    var cells = Capture(camera, target, image);
                    File.WriteAllBytes(Path.Combine(output, name + ".png"), image.EncodeToPNG());
                    LiberaTestCapture.Save(image, name);
                    var (same, other) = (cells.Count(c => c.g > 50 && c.g > c.r * 1.5f), cells.Count(c => c.r > 50));
                    Debug.Log("LIBERAFX " + name + " green " + same + " red " + other);
                    Require(same > 1000 && other == 0, name + " has not the numbers of Core: " + same + " green and " + other + " red pixels.");
                    Require(player.Stop() == NativeResult.Ok, "Stop failed.");
                    UnityEngine.Object.DestroyImmediate(owner); owner = null;
                }
                foreach (var name in AngleBalls)
                {
                    owner = new GameObject("Procedural " + name) { layer = 8 }; owner.SetActive(false);
                    var player = owner.AddComponent<LiberaFxEffect>();
                    var package = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>("Assets/ProceduralFixtures/" + name + ".lfxp");
                    Require(package && player.ConfigureForSession(package, null, true) == NativeResult.Ok, "Configure failed.");
                    owner.SetActive(true);
                    Require(player.Play() == NativeResult.Ok && player.AdvancePreview(.1) == NativeResult.Ok, name + ": " + player.LastError);
                    camera.transform.rotation = Quaternion.identity; camera.fieldOfView = 100;
                    // From its middle every back face is looked at straight.
                    foreach (var (view, distance, wanted) in new[] { ("orthographic", 5f, .36f), ("perspective", 1.5f, .503f), ("inside", 0f, 0f) })
                    {
                        camera.orthographic = view == "orthographic"; camera.transform.position = new Vector3(0, 0, -distance);
                        await NextFrame();
                        var ball = Capture(camera, target, image);
                        File.WriteAllBytes(Path.Combine(output, name + "-" + view + ".png"), image.EncodeToPNG());
                        LiberaTestCapture.Save(image, name + "-" + view);
                        var (red, green) = (ball.Count(c => c.r > 50), ball.Count(c => c.g > 50 && c.r <= 50));
                        var expected = name == FresnelBall ? wanted : 0;
                        var part = red / (float)Math.Max(red + green, 1);
                        Debug.Log("LIBERAFX " + name + " " + view + " green " + green + " red " + red + " part " + part);
                        Require(red + green > 5000 && Math.Abs(part - expected) < .02f, name + ", " + view + ": " + part + " of the ball is red, not " + expected + ".");
                    }
                    Require(player.Stop() == NativeResult.Ok, "Stop failed.");
                    UnityEngine.Object.DestroyImmediate(owner); owner = null;
                }
                foreach (var name in NormalBalls)
                {
                    owner = new GameObject("Procedural " + name) { layer = 8 }; owner.SetActive(false);
                    var player = owner.AddComponent<LiberaFxEffect>();
                    var package = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>("Assets/ProceduralFixtures/" + name + ".lfxp");
                    Require(package && player.ConfigureForSession(package, null, true) == NativeResult.Ok, "Configure failed.");
                    owner.SetActive(true);
                    Require(player.Play() == NativeResult.Ok, name + ": " + player.LastError);
                    camera.nearClipPlane = .01f;
                    var turned = Quaternion.AngleAxis(40, new Vector3(1, 2, 3));
                    var (straight, aslant) = (new Vector3(0, 0, -3), new Vector3(1.6f, 1.2f, 1.8f));
                    // Turning or mirroring the owner changes nothing; from inside one sees the other side.
                    var time = 0.0; // the owner is read when the effect advances
                    foreach (var (view, eye, angle, rotation, scale) in new[] { ("front", straight, 60f, Quaternion.identity, 1f), ("aslant", aslant, 60f, Quaternion.identity, 1f),
                        ("turned", aslant, 60f, turned, 1f), ("mirrored", aslant, 60f, turned, -1f), ("orthographic", aslant, 0f, turned, 1f), ("inside", straight * .001f, 100f, turned, 1f) })
                    {
                        owner.transform.rotation = rotation; owner.transform.localScale = new Vector3(scale, 1, 1);
                        camera.orthographic = angle == 0; if (angle > 0) camera.fieldOfView = angle;
                        camera.transform.position = eye; camera.transform.LookAt(Vector3.zero);
                        Require(player.AdvancePreview(time += .1) == NativeResult.Ok, name + ": " + player.LastError);
                        await NextFrame();
                        var ball = Capture(camera, target, image);
                        File.WriteAllBytes(Path.Combine(output, name + "-" + view + ".png"), image.EncodeToPNG());
                        LiberaTestCapture.Save(image, name + "-" + view);
                        CheckNormals(owner.transform, camera, ball, image.width, image.height, name, view);
                    }
                    // Two cameras in one frame.
                    owner.transform.localScale = Vector3.one; camera.fieldOfView = 60;
                    await NextFrame();
                    foreach (var (view, eye) in new[] { ("first camera", straight), ("second camera", aslant) })
                    {
                        camera.transform.position = eye; camera.transform.LookAt(Vector3.zero);
                        CheckNormals(owner.transform, camera, Capture(camera, target, image), image.width, image.height, name, view);
                    }
                    Require(player.Stop() == NativeResult.Ok, "Stop failed.");
                    UnityEngine.Object.DestroyImmediate(owner); owner = null;
                }
                LiberaFxProceduralCacheVerification.RunSharedShader(fixtures); // #272: after the captures (it adds textures)
                File.WriteAllText(Path.Combine(output, "proof.txt"), "PASS: compiler-produced Slash/Shockwave/Beam packages; D3D11 compute, Model Draw, animated frames and stop disappearance.\n");
                Debug.Log("LIBERAFX PROCEDURAL VERIFICATION PASS");
            }
            catch (Exception error) { Debug.LogException(error); exit = 1; }
            finally
            {
                RenderTexture.active = null;
                if (owner) UnityEngine.Object.DestroyImmediate(owner);
                if (cameraObject) UnityEngine.Object.DestroyImmediate(cameraObject);
                if (target) { target.Release(); UnityEngine.Object.DestroyImmediate(target); }
                if (image) UnityEngine.Object.DestroyImmediate(image);
                GraphicsSettings.defaultRenderPipeline = project;
                QualitySettings.renderPipeline = quality;
                LiberaVerification.End(exit);
            }
        }
        // The mesh that is drawn has the vertices that Core gives in the editor, in the same order, all moved by the model's pivot.
        private static float[][] Numbers(string path) => File.ReadAllLines(path)
            .Select(line => line.Split(' ').Select(part => float.Parse(part, System.Globalization.CultureInfo.InvariantCulture)).ToArray()).ToArray();
        private static async Task HasCoreVertices(GameObject owner, string name, string fixture, Camera camera, RenderTexture target, Texture2D image, string output)
        {
            var wanted = Numbers(fixture + ".vertices.txt").Select(at => new Vector3(at[0], at[1], at[2])).ToArray();
            var package = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>("Assets/ProceduralFixtures/" + name + ".lfxp");
            Require(package, "Package importer did not produce a compiled asset.");
            owner.SetActive(false);
            var player = owner.AddComponent<LiberaFxEffect>();
            Require(player.ConfigureForSession(package, LiberaPerViewVerification.GpuBindings(package.PackageBytes), true) == NativeResult.Ok, "Configure failed.");
            owner.SetActive(true);
            Require(player.Play() == NativeResult.Ok, "Play: " + player.LastError);
#if LIBERA_UNITY_SPLINES
            var spline = name == SplineBeam ? owner.AddComponent<SplineContainer>().Spline : null;
            void Place(bool moved)
            {
                if (spline == null) return;
                spline.Clear();
                foreach (var knot in Numbers(fixture + ".knots.txt"))
                    spline.Add(new BezierKnot(new float3(knot[0], knot[1] + (moved ? 0 : .5f), moved ? knot[2] : 0),
                        new float3(knot[3], knot[4], knot[5]), new float3(knot[6], knot[7], knot[8]), quaternion.identity), TangentMode.Broken);
            }
            Place(false);
#endif
            for (var i = 1; i <= 10; ++i)
            {
#if LIBERA_UNITY_SPLINES
                if (i == 6) Place(true);
#endif
                Require(player.AdvancePreview(i * .02) == NativeResult.Ok, name + ": " + player.LastError);
            }
            await NextFrame();
            var drawn = Capture(camera, target, image);
            File.WriteAllBytes(Path.Combine(output, name + ".png"), image.EncodeToPNG());
            LiberaTestCapture.Save(image, name);
            Require(drawn.Count(c => c.r > 2 || c.g > 2 || c.b > 2) > 20, name + " produced no visible pixels.");
            var made = Resources.FindObjectsOfTypeAll<Mesh>().Where(mesh => mesh.vertexCount == wanted.Length && mesh.isReadable).Select(mesh => mesh.vertices).ToArray();
            Require(made.Length > 0, "No mesh of " + wanted.Length + " vertices.");
            var apart = made.Min(vertices => vertices.Zip(wanted, (a, b) => (a - vertices[0] - (b - wanted[0])).magnitude).Max());
            Require(apart < 1e-5f, name + ": a vertex is " + apart + " m from the place that Core gives.");
            Debug.Log("LIBERAFX SWEEP VERTICES " + name + " " + wanted.Length + " apart " + apart);
            Require(player.Stop() == NativeResult.Ok, "Stop failed.");
        }
        // Until its points are there the model draws nothing and says so once; then it appears without a restart.
        private static async Task AppearsWithItsPoints(GameObject owner, string name, Camera camera, RenderTexture target,
            Texture2D image, string output)
        {
#if LIBERA_UNITY_SPLINES
            var told = 0;
            void Count(string text, string stack, LogType type)
            {
                if (type == LogType.Warning && text.Contains("draws nothing until the Point Set 'Places' has points.")) ++told;
            }
            Application.logMessageReceived += Count;
            try
            {
                var package = AssetDatabase.LoadAssetAtPath<LiberaFxEffectAsset>("Assets/ProceduralFixtures/" + name + ".lfxp");
                Require(package, "Package importer did not produce a compiled asset.");
                owner.SetActive(false);
                var player = owner.AddComponent<LiberaFxEffect>();
                Require(player.ConfigureForSession(package, LiberaPerViewVerification.GpuBindings(package.PackageBytes), true) == NativeResult.Ok, "Configure failed.");
                owner.SetActive(true);
                Require(player.Play() == NativeResult.Ok, "Play: " + player.LastError);
                for (var i = 1; i <= 5; ++i)
                    Require(player.AdvancePreview(i * .02) == NativeResult.Ok, name + " without its spline: " + player.LastError);
                await NextFrame();
                Require(Capture(camera, target, image).All(c => c.r <= 2 && c.g <= 2 && c.b <= 2), name + " drew something without points.");
                Require(told == 1, name + " must say once why it draws nothing, not " + told + " times.");
                var container = owner.AddComponent<SplineContainer>();
                var spline = container.Spline;
                spline.Clear();
                foreach (var point in new[] { new float3(-1, 0, 0), new float3(0, 0, 1), new float3(1, 0, 0) })
                    spline.Add(new BezierKnot(point), TangentMode.Linear);
                for (var i = 6; i <= 10; ++i)
                    Require(player.AdvancePreview(i * .02) == NativeResult.Ok, name + " with its spline: " + player.LastError);
                await NextFrame();
                var drawn = Capture(camera, target, image);
                File.WriteAllBytes(Path.Combine(output, name + ".png"), image.EncodeToPNG());
                LiberaTestCapture.Save(image, name);
                Require(drawn.Count(c => c.r > 2 || c.g > 2 || c.b > 2) > 20, name + " did not appear with its points.");
                Require(told == 1 && player.Stop() == NativeResult.Ok, name + ": stop, or its message came again.");
            }
            finally { Application.logMessageReceived -= Count; }
#else
            await Task.CompletedTask;
            throw new InvalidOperationException("Install com.unity.splines (2.0 or later) in the verification project.");
#endif
        }
        private static Task NextFrame()
        {
            var completion = new TaskCompletionSource<bool>();
            EditorApplication.delayCall += () => completion.SetResult(true);
            return completion.Task;
        }
        private static Color32[] Capture(Camera camera, RenderTexture target, Texture2D image)
        {
            camera.Render(); RenderTexture.active = target;
            image.ReadPixels(new Rect(0, 0, target.width, target.height), 0, 0); image.Apply();
            LiberaTestCapture.Save(image, "image");
            RenderTexture.active = null; return image.GetPixels32();
        }
    }
}
