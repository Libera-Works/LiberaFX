using System;

namespace LiberaFx.Unity
{
    internal struct ParticleSpriteSample
    {
        public double u, v, width, height, x, y, rotation, scaleX, scaleY;
        public uint cell;
    }
    // The Sprite editor timeline (LbParticleSprite.h): validated and sampled by Core through
    // liberafx/LbInteropParticleSprite.h. The serialized fields are the render payload's.
    [Serializable]
    internal sealed class ParticleSpriteAnimation
    {
        public int version, partCount;
        public double[] values = Array.Empty<double>();
        [NonSerialized] private IntPtr native;
        [NonSerialized] private double[] configured = Array.Empty<double>();

        ~ParticleSpriteAnimation()
        {
            if (native != IntPtr.Zero) NativeParticleSprite.libera_particle_sprite_animation_destroy(native);
        }

        internal unsafe void Validate()
        {
            if (version != 1 || partCount < 0 || partCount > 32 || values == null)
                throw new InvalidOperationException("Invalid particle sprite timeline.");
            if (native != IntPtr.Zero && ReferenceEquals(configured, values)) return;
            if (native != IntPtr.Zero) NativeParticleSprite.libera_particle_sprite_animation_destroy(native);
            native = IntPtr.Zero;
            configured = Array.Empty<double>();
            if (values.Length == 0 && partCount == 0) return;
            int result;
            fixed (double* data = values)
                result = NativeParticleSprite.libera_particle_sprite_animation_create(data, (ulong)values.Length, (uint)partCount, out native);
            if (result != NativeParticleSprite.Ok)
                throw new InvalidOperationException("Invalid particle sprite timeline: " + result + ".");
            configured = values;
        }

        private NativeParticleSpriteSample NativeSample(int part, double age, bool frameBlend)
        {
            Validate();
            var sample = new NativeParticleSpriteSample { structSize = (uint)System.Runtime.InteropServices.Marshal.SizeOf<NativeParticleSpriteSample>() };
            var result = part < 0 || native == IntPtr.Zero ? NativeParticleSprite.InvalidArgument :
                NativeParticleSprite.libera_particle_sprite_animation_sample(native, (uint)part, age, frameBlend ? 1u : 0u, ref sample);
            if (result != NativeParticleSprite.Ok) throw new InvalidOperationException("Invalid particle sprite age/part: " + result + ".");
            return sample;
        }

        internal unsafe ParticleSpriteSample Sample(int part, double age)
        {
            var sample = NativeSample(part, age, false);
            return new ParticleSpriteSample
            {
                u = sample.uv[0], v = sample.uv[1], width = sample.uv[2], height = sample.uv[3],
                x = sample.x, y = sample.y, rotation = sample.rotation, scaleX = sample.scaleX, scaleY = sample.scaleY,
                cell = sample.cell
            };
        }

        // The material flipbook channels 4-15 of one part at an age (LbParticleSprite.h, sprite-materials.md):
        // the current and next cell rects (u, v, width, height, top-left origin), the blend between them
        // (0 unless frameBlend), the frame position (index + fraction), the frame count and the phase.
        internal unsafe void Flipbook(int part, double age, bool frameBlend, float[] channels, int offset)
        {
            var sample = NativeSample(part, age, frameBlend);
            for (var i = 0; i < 4; ++i)
            {
                channels[offset + i] = (float)sample.uv[i];
                channels[offset + 4 + i] = (float)sample.nextUv[i];
            }
            channels[offset + 8] = (float)sample.blend;
            channels[offset + 9] = (float)sample.framePosition;
            channels[offset + 10] = (float)sample.frameCount;
            channels[offset + 11] = (float)sample.phase;
        }

        internal bool TextureMatches(int width, int height)
        {
            Validate();
            if (native == IntPtr.Zero) return true;
            if (width < 0 || height < 0) return false;
            return NativeParticleSprite.libera_particle_sprite_animation_texture_matches(native, (uint)width, (uint)height, out var matches) ==
                NativeParticleSprite.Ok && matches != 0;
        }

        internal void ValidateGpuPrecision()
        {
            Validate();
            if (native == IntPtr.Zero) return;
            var info = new NativeParticleSpriteAnimationInfo { structSize = 16 };
            if (NativeParticleSprite.libera_particle_sprite_animation_info(native, ref info) != NativeParticleSprite.Ok || info.gpuCompatible == 0)
                throw new InvalidOperationException("Sprite timing exceeds GPU float precision.");
        }
    }
}
