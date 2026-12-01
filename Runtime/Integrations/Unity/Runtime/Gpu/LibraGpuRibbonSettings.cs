using System;
using UnityEngine;

namespace LiberaFx.Unity
{
    // Adapter-private inputs only. This is not a renderer descriptor or a public
    // capability. Arrays supplied by the caller are packed into a private copy.
    internal sealed class LibraGpuRibbonSettings
    {
        internal readonly struct Key
        {
            internal readonly double distance, value, inSlope, outSlope, inWeight, outWeight;
            internal readonly int interpolation;
            internal Key(double distance, double value, double inSlope, double outSlope,
                double inWeight, double outWeight, int interpolation)
            {
                this.distance=distance; this.value=value; this.inSlope=inSlope; this.outSlope=outSlope;
                this.inWeight=inWeight; this.outWeight=outWeight; this.interpolation=interpolation;
            }
        }
        internal readonly struct Wave
        {
            internal readonly double amplitude, distanceCycles, cyclesPerSecond, phaseCycles;
            internal Wave(double amplitude, double distanceCycles, double cyclesPerSecond, double phaseCycles)
            {
                this.amplitude=amplitude; this.distanceCycles=distanceCycles;
                this.cyclesPerSecond=cyclesPerSecond; this.phaseCycles=phaseCycles;
            }
        }

        internal readonly int capacity, planes, trailPoints;
        internal readonly float minDistance, widthScale;
        internal readonly bool hasProfile, hasWave;
        internal readonly Vector4 wave;
        readonly Vector4[] keys;
        internal int KeyCount => keys.Length / 2;
        internal bool IsLegacy => planes==1 && trailPoints==0 && !hasProfile;
        internal bool Indirect => planes==2 || hasProfile || trailPoints!=0;
        internal int VertexCount => checked(capacity*(trailPoints==0?1:trailPoints-1)*6*planes*(hasProfile?16:1));

        internal static LibraGpuRibbonSettings Legacy(int capacity) =>
            new LibraGpuRibbonSettings(capacity, 1, 0, 0, 0, null, null);

        internal LibraGpuRibbonSettings(int capacity, int planes, int trailPoints, double minDistance,
            double widthScale, Key[] profile, Wave? widthWave)
        {
            if (capacity<1 || capacity>256 || (planes!=1 && planes!=2) ||
                (trailPoints!=0 && (capacity>64 || trailPoints<2 || trailPoints>8)))
                throw new ArgumentOutOfRangeException(nameof(capacity), "Invalid private Ribbon bounds.");
            if (trailPoints==0 && minDistance!=0)
                throw new ArgumentException("Chain must not carry a Trail threshold.");
            this.minDistance=trailPoints==0 ? 0 : CheckedFloat(minDistance, .0001, 10000);
            if (profile==null && (widthWave.HasValue || widthScale!=0))
                throw new ArgumentException("Width settings require an explicit profile.");
            if (profile!=null && (profile.Length<1 || profile.Length>32))
                throw new ArgumentException("A profile requires 1..32 keys.");
            this.capacity=capacity; this.planes=planes; this.trailPoints=trailPoints;
            hasProfile=profile!=null; hasWave=widthWave.HasValue;
            this.widthScale=hasProfile ? CheckedFloat(widthScale, 0, 10000) : 0;
            keys=new Vector4[hasProfile ? profile.Length*2 : 0];
            var previous=-1f;
            if (hasProfile)
                for (int i=0; i<profile.Length; ++i)
                {
                    var k=profile[i];
                    var distance=CheckedFloat(k.distance, 0, 1);
                    if (distance<=previous || k.interpolation<0 || k.interpolation>2)
                        throw new ArgumentException("Profile distances must advance after float conversion and interpolation must be 0..2.");
                    keys[2*i]=new Vector4(distance, CheckedFloat(k.value, 0, 1e6),
                        CheckedFloat(k.inSlope, -1e6, 1e6), CheckedFloat(k.outSlope, -1e6, 1e6));
                    var inWeight=CheckedFloat(k.inWeight, .01, .99);
                    var outWeight=CheckedFloat(k.outWeight, .01, .99);
                    var flags=(Math.Abs(k.inWeight-1.0/3.0)<1e-9 ? 1 : 0) |
                        (Math.Abs(k.outWeight-1.0/3.0)<1e-9 ? 2 : 0);
                    keys[2*i+1]=new Vector4(inWeight, outWeight, k.interpolation, flags);
                    previous=distance;
                }
            if (hasWave)
            {
                var w=widthWave.Value;
                wave=new Vector4(CheckedFloat(w.amplitude, 0, 1), CheckedFloat(w.distanceCycles, 0, 2),
                    CheckedFloat(w.cyclesPerSecond, -10, 10), CheckedFloat(w.phaseCycles, 0, 1));
            }
        }

        // Validate the original double first: e.g. (float)0.0001 is slightly
        // below the double lower bound and is nevertheless a valid conversion.
        static float CheckedFloat(double value, double low, double high)
        {
            if (double.IsNaN(value) || double.IsInfinity(value) || value<low || value>high)
                throw new ArgumentOutOfRangeException(nameof(value));
            var result=(float)value;
            const float minNormal=1.17549435E-38f;
            if (float.IsInfinity(result) || (value!=0 && result==0) ||
                (result!=0 && Math.Abs(result)<minNormal))
                throw new ArgumentOutOfRangeException(nameof(value), "Normal float conversion required.");
            return result;
        }

        internal Vector4[] CopyPackedKeys() => (Vector4[])keys.Clone();
    }
}
