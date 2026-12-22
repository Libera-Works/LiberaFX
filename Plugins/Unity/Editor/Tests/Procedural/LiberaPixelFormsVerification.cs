using System;
using System.Collections.Generic;
using System.Linq;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity.Editor
{
    /// <summary>Draws pixel programs with both forms of a material's shader (#357): the pictures are the same, also when the large
    /// form keeps its values in the registers that the small one does not have. LiberaProceduralVerification.Run calls it.</summary>
    internal static class LiberaPixelFormsVerification
    {
        private const int Width = 128, Height = 64;
        private const int None = 8388607; // kPixelNoInput (LbPixelProgram.h)
        private const float Time = 0.7f;

        /// <summary>A program under construction; an input below 0 is a constant row.</summary>
        private sealed class Program
        {
            public readonly List<float[]> Steps = new List<float[]>();
            public readonly List<Vector4> Constants = new List<Vector4>();
            public int Value(float x, float y = 0, float z = 0, float w = 0) { Constants.Add(new Vector4(x, y, z, w)); return -Constants.Count; }
            public Program Step(int operation, int to, int a = None, int b = None, int c = None, int d = None)
            {
                Steps.Add(new float[] { operation, to, a, b, c, d, 0, 0 });
                return this;
            }
            /// <summary>The rows; every register but the UV moved up by `move`.</summary>
            public Vector4[] Rows(int move)
            {
                float Input(float at) => at > 0 && at < None ? at + move : at;
                return Steps.SelectMany(s => new[] {
                    new Vector4(s[0], s[1] + move, Input(s[2]), Input(s[3])), new Vector4(Input(s[4]), Input(s[5]), s[6], s[7]) }).Concat(Constants).ToArray();
            }
            public int Result => (int)Steps[Steps.Count - 1][1];
        }

        public static void Run(Shader shader)
        {
            Require(shader && shader.isSupported && !UnityEditor.ShaderUtil.ShaderHasError(shader), "the shader of the two forms failed.");
            var material = new Material(shader);
            try
            {
                var program = new Program();
                program.Step(1024, 1);
                var size = Both(material, "Pixel Size", program);
                Require(size.All(c => Mathf.Abs(c.r - 1f / Width) < 1e-5f && Mathf.Abs(c.g - 1f / Height) < 1e-5f), "Pixel Size is not one pixel.");

                // 0.7 s of a period of 2 s move the UV by 0.35 of (1, 0.5).
                program = new Program();
                program.Step(1028, 1, 0, program.Value(1, 0.5f, 2));
                var moved = Both(material, "Scroll UV", program);
                Require(Mathf.Abs(moved.Min(c => c.r) - (0.5f / Width + 0.35f)) < 1e-4f && Mathf.Abs(moved.Min(c => c.g) - (0.5f / Height + 0.175f)) < 1e-4f,
                    "Scroll UV is at another place.");

                program = new Program();
                program.Step(1036, 1, 0, program.Value(4, 4, 7), program.Value(3, 0.5f));
                Changes(Both(material, "Curl", program), "Curl");

                // Every register is in use at once, with noise, a moved UV, an input that is not there and a saturated result.
                program = new Program();
                program.Step(1028, 1, 0, program.Value(0.5f, 1, 3));
                program.Step(1036, 2, 1, program.Value(3, 3, 5), program.Value(4, 0.5f));
                program.Step(1035, 3, 1, program.Value(6, 6, 9), program.Value(3, 0.5f));
                program.Step(1031, 4, 0, program.Value(0.5f, 0.5f, 2));
                program.Step(1024, 5);
                program.Step(1000, 6, 3, 4, 2);
                program.Step(1042, 7, 3, 4, None, 6);
                program.Step(1004, 7, 7, 2, 6, 5);
                program.Step(1003, 6, 1, 3, 4, 7);
                program.Step(1000, 1 + 256, 7, program.Value(0.15f, 0.15f, 0.15f, 0.15f), 6);
                program.Step(3, 1, 1, program.Value(0));
                Changes(Both(material, "all registers", program), "all registers");
            }
            finally { UnityEngine.Object.DestroyImmediate(material); }
        }

        private static Color[] Both(Material material, string name, Program program)
        {
            var small = Draw(material, 0, program, 0);
            Require(small.All(c => new[] { c.r, c.g, c.b, c.a }.All(v => !float.IsNaN(v) && !float.IsInfinity(v))), name + " has values that are no numbers.");
            foreach (var move in new[] { 0, 24 })
            {
                var large = Draw(material, 1, program, move);
                var apart = small.Zip(large, (a, b) => Mathf.Max(Mathf.Abs(a.r - b.r), Mathf.Abs(a.g - b.g), Mathf.Abs(a.b - b.b), Mathf.Abs(a.a - b.a))).Max();
                Require(apart < 1e-4f, name + ": the two forms are " + apart + " apart, with the registers moved by " + move + ".");
            }
            return small;
        }

        private static void Changes(Color[] picture, string name) =>
            Require(picture.Max(c => c.r) - picture.Min(c => c.r) > 0.1f, name + " is one flat colour.");

        private static Color[] Draw(Material material, int pass, Program program, int move)
        {
            var rows = program.Rows(move);
            var buffer = new ComputeBuffer(rows.Length, 16);
            var target = new RenderTexture(Width, Height, 0, RenderTextureFormat.ARGBFloat, RenderTextureReadWrite.Linear);
            var image = new Texture2D(Width, Height, TextureFormat.RGBAFloat, false, true);
            var commands = new CommandBuffer();
            var before = RenderTexture.active;
            try
            {
                buffer.SetData(rows);
                // Before the first draw: a step count that nobody set is a very long loop.
                material.SetBuffer("_Rows", buffer);
                material.SetInteger("_StepCount", program.Steps.Count);
                material.SetInteger("_ResultInput", program.Result + move);
                material.SetFloat("_LocalTime", Time);
                commands.SetRenderTarget(target);
                commands.ClearRenderTarget(false, true, new Color(-5, -5, -5, -5));
                commands.DrawProcedural(Matrix4x4.identity, material, pass, MeshTopology.Triangles, 3);
                Graphics.ExecuteCommandBuffer(commands);
                RenderTexture.active = target;
                image.ReadPixels(new Rect(0, 0, Width, Height), 0, 0);
                return image.GetPixels();
            }
            finally
            {
                RenderTexture.active = before;
                commands.Release(); buffer.Release(); target.Release();
                UnityEngine.Object.DestroyImmediate(target); UnityEngine.Object.DestroyImmediate(image);
            }
        }

        private static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException("The two forms of a pixel program: " + message);
        }
    }
}
