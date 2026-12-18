using System.Security.Cryptography;
using System.Text;

namespace LiberaFx.Converter.Gpu;

/// <summary>Content hashes of canonical program text (lower-case SHA-256 of the UTF-8 bytes).</summary>
internal static class GpuHash
{
    internal static string Of(string text) => Convert.ToHexStringLower(SHA256.HashData(Encoding.UTF8.GetBytes(text)));
}
