using Avalonia.Media;

namespace LiberaFx.Models.Graph;

public readonly record struct RgbaColor(double R, double G, double B, double A)
{
    public bool IsValid => double.IsFinite(R) && R >= 0 && double.IsFinite(G) && G >= 0 &&
                           double.IsFinite(B) && B >= 0 && double.IsFinite(A) && A is >= 0 and <= 1;
    public double Intensity => Math.Max(1, Math.Max(R, Math.Max(G, B)));
    /// <summary>The colour as an engine puts it on the screen. The numbers are linear light, and a screen takes sRGB. Of a light above 1 the hue is shown.</summary>
    public Color Preview => Color.FromArgb(ToByte(A), ToByte(ToScreen(R / Intensity)), ToByte(ToScreen(G / Intensity)), ToByte(ToScreen(B / Intensity)));
    public double[] Components => [R, G, B, A];

    /// <summary>The numbers of a colour that is written as on the screen, such as a hex code.</summary>
    public static RgbaColor FromScreen(Color color) => new(ToLinear(color.R / 255.0), ToLinear(color.G / 255.0), ToLinear(color.B / 255.0), color.A / 255.0);

    public static double ToScreen(double linear) => linear <= 0.0031308 ? 12.92 * linear : 1.055 * Math.Pow(linear, 1 / 2.4) - 0.055;
    private static double ToLinear(double screen) => screen <= 0.04045 ? screen / 12.92 : Math.Pow((screen + 0.055) / 1.055, 2.4);

    private static byte ToByte(double value) => (byte)Math.Round(Math.Clamp(value, 0, 1) * 255);
}
