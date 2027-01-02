#if UNITY_EDITOR
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text;
using UnityEditor;
using UnityEngine;
using UnityEngine.SceneManagement;

namespace LiberaFx.Unity.Editor
{
    /// <summary>
    /// #400 LiberaFxPreviewPictures without the connection: three pictures of each fluid in linear light with their cover, all rows in
    /// order, white behind nothing is exactly 1, the same request twice gives the same, a connection that is full, a cancel, and requests
    /// that are refused. The open scene stays as it was. Fixtures: LIBERAFX_UNITY_FLUID_SAMPLES. Run with -quit.
    /// </summary>
    public static class LiberaFxPreviewPicturesVerification
    {
        const int Size = 128;

        [Serializable]
        sealed class Message
        {
            public string type, requestId, error, black, white;
            public int index, row, rows, pictures;
        }

        sealed class Reader
        {
            internal readonly List<byte[][]> Pictures = new List<byte[][]>();
            internal Message Result;
            internal int Full; // so many times there is no room
            byte[][] rows = { Array.Empty<byte>(), Array.Empty<byte>() };

            internal bool Take(string text)
            {
                Require(Encoding.UTF8.GetByteCount(text) < 1024 * 1024, "A message is larger than 1 MiB.");
                var message = JsonUtility.FromJson<Message>(text);
                if (message.type == "preview_pictures_result")
                {
                    Result = message;
                    return true;
                }
                Require(message.type == "preview_pictures_part" && message.index == Pictures.Count && message.row * Size * 6 == rows[0].Length, "A part is out of order.");
                var count = message.rows * Size * 6;
                rows[0] = rows[0].Concat(LiberaFxPreviewPictures.Expand(Convert.FromBase64String(message.black), count)).ToArray();
                rows[1] = rows[1].Concat(LiberaFxPreviewPictures.Expand(Convert.FromBase64String(message.white), count)).ToArray();
                if (rows[0].Length != Size * Size * 6) return true;
                Pictures.Add(rows);
                rows = new[] { Array.Empty<byte>(), Array.Empty<byte>() };
                return true;
            }

            internal bool HasRoom() => Full-- <= 0;
        }

        public static void Run()
        {
            var samples = Environment.GetEnvironmentVariable("LIBERAFX_UNITY_FLUID_SAMPLES");
            Require(!string.IsNullOrEmpty(samples) && Directory.Exists(samples), "Set LIBERAFX_UNITY_FLUID_SAMPLES to the fluid samples.");
            var before = SceneManager.GetActiveScene().rootCount;
            foreach (var name in new[] { "Fluid3DSmoke", "FluidSmoke" })
            {
                var flat = name == "FluidSmoke"; // it lies around the origin
                var question = Question(File.ReadAllBytes(Path.Combine(samples, name + ".lfxp")), flat ? "0,0,0" : "0.5,0.5,0.5", 1.5f);
                var seen = Ask(question, new Reader { Full = 5 });
                Require(string.IsNullOrEmpty(seen.Result.error) && seen.Result.pictures == 3 && seen.Pictures.Count == 3, name + ": three pictures: " + seen.Result.error);
                var covered = 0;
                var brightest = 0f;
                for (var at = 0; at < Size * Size; at++)
                {
                    var light = Pixel(seen.Pictures[2][0], at);
                    var behind = Pixel(seen.Pictures[2][1], at);
                    var cover = 1 - ((behind - light).x + (behind - light).y + (behind - light).z) / 3;
                    Require(cover > -.02f && cover < 1.02f, name + ": cover " + cover + " at " + at);
                    if (cover > .02f || light.x > .02f) covered++;
                    brightest = Mathf.Max(brightest, light.x, light.y, light.z);
                }
                Debug.Log($"OBS: {name} after 1 s: {covered} pixels covered, brightest light {brightest:F3}");
                Require(covered > 200 && covered < Size * Size, name + " is in the picture and does not fill it.");
                Require(Pixel(seen.Pictures[0][1], 0) == Vector3.one && Pixel(seen.Pictures[0][0], 0) == Vector3.zero, "White behind nothing is 1, black is 0.");
                var again = Ask(question, new Reader());
                for (var index = 0; index < 3; index++)
                    Require(seen.Pictures[index][0].SequenceEqual(again.Pictures[index][0]), name + ": the same request gives the same picture " + index + ".");
            }

            var smoke = File.ReadAllBytes(Path.Combine(samples, "Fluid3DSmoke.lfxp"));
            var reader = new Reader();
            using (var pictures = new LiberaFxPreviewPictures(reader.Take, reader.HasRoom))
            {
                Require(!pictures.Take("{\"type\":\"asset_catalog\",\"requestId\":\"b\"}", -1), "Another question is not taken.");
                Require(pictures.Take(Question(smoke, "0.5,0.5,0.5", 1.5f), -1) && pictures.Busy, "The request is taken.");
                Require(pictures.Take(Question(smoke, "0.5,0.5,0.5", 1.5f), -1) && reader.Result.error.Contains("earlier request"), "A second request is refused.");
                reader.Result = null;
                while (reader.Pictures.Count == 0) pictures.Tick();
                Require(pictures.Take("{\"type\":\"preview_pictures_cancel\",\"requestId\":\"a\"}", -1) && !pictures.Busy && reader.Result == null, "A cancel ends without a result.");
                Require(pictures.Take(Question(smoke, "0.5,0.5,0.5", -1), -1) && reader.Result.error.Contains("Invalid"), "A box without a size is refused.");
                Require(Ask(Question(new byte[] { 1, 2, 3 }, "0,0,0", 1), new Reader()).Result.error.Length > 0, "A package that is none gives an error.");
            }
            Require(SceneManager.GetActiveScene().rootCount == before, "The open scene is as it was.");
            Debug.Log("LIBERA FX preview pictures PASS");
        }

        static Reader Ask(string question, Reader reader)
        {
            using (var pictures = new LiberaFxPreviewPictures(reader.Take, reader.HasRoom))
            {
                Require(pictures.Take(question, -1), "The request is taken.");
                for (var update = 0; pictures.Busy; update++)
                {
                    Require(update < 100000, "The pictures do not end.");
                    pictures.Tick();
                }
            }
            Require(reader.Result != null, "There is a result.");
            return reader;
        }

        static string Question(byte[] package, string center, float size)
        {
            var bindings = Encoding.ASCII.GetBytes("null");
            var payload = Encoding.ASCII.GetBytes("LFXU").Concat(BitConverter.GetBytes(bindings.Length)).Concat(bindings).Concat(package).ToArray();
            var side = size.ToString(System.Globalization.CultureInfo.InvariantCulture);
            return "{\"type\":\"preview_pictures\",\"requestId\":\"a\",\"format\":\"rgb16f\",\"package\":\"" +
                Convert.ToBase64String(LiberaFxPreviewPictures.Compress(payload, 0, payload.Length)) + "\",\"packageBytes\":" + payload.Length +
                ",\"steps\":[10,30,60],\"width\":" + Size + ",\"height\":" + Size + ",\"seed\":7,\"view\":{\"center\":[" + center +
                "],\"forward\":[0,0,1],\"up\":[0,1,0],\"width\":" + side + ",\"height\":" + side + ",\"depth\":1}}";
        }

        static Vector3 Pixel(byte[] picture, int index)
        {
            float Lane(int channel) => Mathf.HalfToFloat(BitConverter.ToUInt16(picture, (index * 3 + channel) * 2));
            return new Vector3(Lane(0), Lane(1), Lane(2));
        }

        static void Require(bool condition, string message)
        {
            if (!condition) throw new InvalidOperationException(message);
        }
    }
}
#endif
