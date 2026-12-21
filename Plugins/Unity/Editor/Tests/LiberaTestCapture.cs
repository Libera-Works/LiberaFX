using System;
using System.IO;
using UnityEngine;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #279: saves an image a verification read back as PNG, only in a full engine run. run-unity-verifications.py
    /// sets LIBERAFX_TEST_CAPTURE_DIR to captures/unity/&lt;verification&gt; (from Select-Tests.py --run --include-engines) and
    /// leaves it unset for timed verifications; unset, Save returns at once and the verification runs exactly as before.
    /// Files are &lt;name&gt;.png, the first image of a name, and &lt;name&gt;_last.png, overwritten by every later one (a polling
    /// loop keeps two images, the last being the one a failure saw). Float textures are linear: they are written as
    /// sRGB. Alpha is written opaque. A failed save is ignored: a capture never changes a verification's result.
    /// </summary>
    public static class LiberaTestCapture
    {
        static readonly string Folder = Environment.GetEnvironmentVariable("LIBERAFX_TEST_CAPTURE_DIR");

        public static void Save(Texture2D texture, string name)
        {
            if (string.IsNullOrEmpty(Folder) || texture == null) return;
            Texture2D copy = null;
            try
            {
                var linear = IsFloat(texture.format);
                var pixels = texture.GetPixels();
                var colors = new Color32[pixels.Length];
                for (var i = 0; i < pixels.Length; i++)
                {
                    var color = linear ? pixels[i].gamma : pixels[i];
                    color.a = 1f;
                    colors[i] = color;
                }
                copy = new Texture2D(texture.width, texture.height, TextureFormat.RGBA32, false);
                copy.SetPixels32(colors);
                var png = copy.EncodeToPNG();
                Directory.CreateDirectory(Folder);
                var path = Path.Combine(Folder, name + ".png");
                if (File.Exists(path)) path = Path.Combine(Folder, name + "_last.png");
                File.WriteAllBytes(path, png);
            }
            catch (Exception)
            {
            }
            finally
            {
                if (copy != null) UnityEngine.Object.DestroyImmediate(copy);
            }
        }

        static bool IsFloat(TextureFormat format) => format switch
        {
            TextureFormat.RHalf or TextureFormat.RGHalf or TextureFormat.RGBAHalf or TextureFormat.RFloat or TextureFormat.RGFloat
                or TextureFormat.RGBAFloat or TextureFormat.RGB9e5Float => true,
            _ => false
        };
    }
}
