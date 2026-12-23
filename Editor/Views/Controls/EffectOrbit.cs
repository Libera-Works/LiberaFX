using Avalonia;

namespace LiberaFx.Views.Controls;

/// <summary>
/// How the editor's own 3D pictures look at effect space: drag to orbit, the wheel to zoom. Effect space is left-handed (X right, Y up,
/// Z forward). Who looks along +Z, as at a text and as a game's camera does, has right on the right; who looks at the front of a model has
/// its right on the left. Every such picture projects with this, so none is mirrored.
/// </summary>
internal sealed class EffectOrbit
{
    private double _yaw, _pitch;
    private double _cosYaw, _sinYaw, _cosPitch, _sinPitch;

    /// <param name="turn">How far around the middle the viewer stands, towards the left of the effect, in radians.</param>
    /// <param name="pitch">How far above.</param>
    /// <param name="front">Looks at the front, against +Z, in place of along +Z.</param>
    public EffectOrbit(double turn = .65, double pitch = .35, bool front = false)
    {
        (_yaw, _pitch) = (front ? -turn : Math.PI + turn, pitch);
        Aim();
    }

    public double Zoom { get; private set; } = 1;

    /// <summary>Turns with a drag: what is near follows the pointer.</summary>
    public void Drag(Vector delta)
    {
        _yaw += delta.X * .012;
        _pitch = Math.Clamp(_pitch + delta.Y * .012, -1.5, 1.5);
        Aim();
    }

    public void Wheel(double steps) => Zoom = Math.Clamp(Zoom * Math.Pow(1.12, steps), .2, 8);

    /// <summary>A place seen from the middle: to the right of the screen, up, and towards the viewer.</summary>
    public (double Right, double Up, double Near) Project(double x, double y, double z)
    {
        var depth = x * _sinYaw + z * _cosYaw;
        return (z * _sinYaw - x * _cosYaw, y * _cosPitch - depth * _sinPitch, y * _sinPitch + depth * _cosPitch);
    }

    /// <summary>A movement on the screen as a movement in effect space, in the plane that faces the viewer.</summary>
    public (double X, double Y, double Z) Unproject(double right, double up) =>
        (-_cosYaw * right - _sinYaw * _sinPitch * up, _cosPitch * up, _sinYaw * right - _cosYaw * _sinPitch * up);

    private void Aim() => (_cosYaw, _sinYaw, _cosPitch, _sinPitch) = (Math.Cos(_yaw), Math.Sin(_yaw), Math.Cos(_pitch), Math.Sin(_pitch));
}
