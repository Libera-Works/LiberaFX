using System;
using System.Collections.Generic;
using System.Linq;
using System.Text;
using UnityEngine;
using UnityEngine.Experimental.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>How a draw combines with a render target slot (post-process.md §1.3; Multiply = destination x source).</summary>
    public enum LiberaFxRenderTargetBlend { Add, Max, Alpha, Multiply }

    /// <summary>One render target slot of the project (docs/design/post-process.md §1.3).</summary>
    public sealed class LiberaFxRenderTargetSlotDefinition
    {
        public string Name { get; internal set; }
        public LiberaFxRenderTargetBlend Blend { get; internal set; }
        public Color Clear { get; internal set; }
        /// <summary>clearMode InUse: the content is kept between frames while any effect draws into the slot.</summary>
        public bool KeepWhileInUse { get; internal set; }
        public bool DepthTest { get; internal set; } = true;
        /// <summary>1 + the last channel that carries a label (R and G only: 2).</summary>
        public int UsedChannels { get; internal set; }
        /// <summary>The format of the automatic texture: enough for the used channels.</summary>
        internal GraphicsFormat Format { get; set; }
    }

    /// <summary>
    /// Render target slots at runtime (docs/design/post-process.md §1.3, §2.1, #112). The project's slot definitions
    /// come from Core (Distortion, as in a new project of the editor); SetSlotDefinitions
    /// replaces them with a project's own list. The game owns the textures: each slot is bound to a per-camera texture
    /// of a format and resolution scale (RegisterRenderTargetFormat) or copied into the game's RenderTexture after
    /// every camera (RegisterRenderTarget). With AutoCreateDefaultSlots (on by default) every slot is bound to a
    /// camera-sized texture (RG16F when only R and G carry labels, else RGBA16F). An unbound slot is skipped: its
    /// renderers do nothing. Sprites under a Render Texture target draw into these textures after
    /// the scene's translucency (built-in: a camera command buffer; URP: LiberaFxPostProcessFeature); the Distortion
    /// slot's consumer is the post-process composite (LiberaFxPostProcess).
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    public static partial class LiberaFxRenderTargetSlots
    {
        public const string Distortion = "Distortion"; // the slot that the module Distortion reads
        public const int MaximumSlots = NativeDescriptions.RenderTargetSlots;

        sealed class Binding
        {
            internal GraphicsFormat format;
            internal float scale = 1;
            internal RenderTexture game;
            internal bool automatic;
        }

        static LiberaFxRenderTargetSlotDefinition[] definitions;
        static readonly Dictionary<string, Binding> bindings = new Dictionary<string, Binding>(StringComparer.Ordinal);
        static bool bindingsInitialized, autoCreate = true;

        /// <summary>The project's slots: the default ones (Distortion) unless SetSlotDefinitions replaced them.</summary>
        public static IReadOnlyList<LiberaFxRenderTargetSlotDefinition> Slots
        {
            get => definitions ?? (definitions = Parse("{}")); // no list: the default slots, from Core
        }

        /// <summary>
        /// Replaces the slot definitions with a project's own: the editor's project.lfxsettings ("renderTargetSlots",
        /// #216), RenderTargets.json ("defaultSlots") or a slot array. null restores the
        /// default slots, and a project file without a list has them too.
        /// Bindings of slots that no longer exist are dropped.
        /// </summary>
        public static void SetSlotDefinitions(string json)
        {
            definitions = json == null ? null : Parse(json);
            // Slot textures follow the new definitions (format, clearing): every camera recreates them on its next draw.
            foreach (var name in bindings.Keys.ToArray()) LiberaFxRenderTargetDraw.ReleaseCameraTextures(name);
            foreach (var name in bindings.Keys.Where(name => Find(name) == null).ToArray()) bindings.Remove(name);
            if (bindingsInitialized && autoCreate) AddAutomaticBindings();
        }

        /// <summary>The slot definition of name, or null.</summary>
        public static LiberaFxRenderTargetSlotDefinition Find(string name)
        {
            foreach (var slot in Slots)
                if (slot.Name == name) return slot;
            return null;
        }

        public static IReadOnlyList<string> GetSlotNames() => Slots.Select(slot => slot.Name).ToArray();

        /// <summary>Binds every slot to a camera-sized texture (on by default); off removes those automatic bindings.</summary>
        public static bool AutoCreateDefaultSlots
        {
            get => autoCreate;
            set
            {
                autoCreate = value;
                if (!bindingsInitialized) return;
                if (value) AddAutomaticBindings();
                else foreach (var name in bindings.Where(pair => pair.Value.automatic).Select(pair => pair.Key).ToArray()) Unbind(name);
            }
        }

        /// <summary>A per-camera texture of format (RG16F, RGBA16F, RGBA8...) at 0.0625..1 of the camera's size.</summary>
        public static bool RegisterRenderTargetFormat(string slot, GraphicsFormat format, float resolutionScale = 1)
        {
            EnsureBindings();
            var scale = NativeDescriptions.libera_render_target_slot_scale(resolutionScale);
            if (Find(slot) == null || format == GraphicsFormat.None || scale == 0 ||
                !SystemInfo.IsFormatSupported(format, FormatUsage.Render))
                return false;
            Unbind(slot);
            bindings[slot] = new Binding { format = format, scale = scale };
            return true;
        }

        /// <summary>
        /// The game's own texture: each camera draws the slot at its own size and copies (resamples) it into texture, so
        /// materials can read it; with several cameras it holds the last one.
        /// </summary>
        public static bool RegisterRenderTarget(string slot, RenderTexture texture)
        {
            EnsureBindings();
            if (Find(slot) == null || !texture) return false;
            Unbind(slot);
            bindings[slot] = new Binding { format = texture.graphicsFormat, game = texture };
            return true;
        }

        /// <summary>The slot is skipped: its renderers do nothing.</summary>
        public static void UnregisterRenderTarget(string slot)
        {
            EnsureBindings();
            Unbind(slot);
        }

        public static bool IsRenderTargetBound(string slot)
        {
            EnsureBindings();
            return slot != null && bindings.ContainsKey(slot);
        }

        /// <summary>Slots that playing effects draw into but nothing is bound to.</summary>
        public static IReadOnlyList<string> GetUnboundSlotsInUse()
        {
            EnsureBindings();
            return LiberaFxRenderTargetDraw.SlotsInUse().Where(slot => !bindings.ContainsKey(slot)).Distinct().ToArray();
        }

        /// <summary>The camera's texture of slot as its last render drew it; null when nothing drew into it.</summary>
        public static RenderTexture GetSlotTexture(Camera camera, string slot) =>
            LiberaFxRenderTargetDraw.CameraTexture(camera, slot);

        internal static bool TryGetBinding(string slot, out GraphicsFormat format, out float scale, out RenderTexture game)
        {
            EnsureBindings();
            format = GraphicsFormat.None;
            scale = 1;
            game = null;
            if (!bindings.TryGetValue(slot, out var binding)) return false;
            if (binding.game == null && !ReferenceEquals(binding.game, null))
            {
                bindings.Remove(slot); // the game's texture was destroyed
                return false;
            }
            format = binding.game ? binding.game.graphicsFormat : binding.format;
            scale = binding.scale;
            game = binding.game;
            return true;
        }

        static void EnsureBindings()
        {
            if (bindingsInitialized) return;
            bindingsInitialized = true;
            if (autoCreate) AddAutomaticBindings();
        }

        static void AddAutomaticBindings()
        {
            foreach (var slot in Slots)
            {
                if (bindings.ContainsKey(slot.Name)) continue;
                var format = slot.Format;
                if (!SystemInfo.IsFormatSupported(format, FormatUsage.Render)) format = GraphicsFormat.R16G16B16A16_SFloat;
                bindings[slot.Name] = new Binding { format = format, automatic = true };
            }
        }

        static void Unbind(string slot)
        {
            if (slot == null || !bindings.Remove(slot)) return;
            LiberaFxRenderTargetDraw.ReleaseCameraTextures(slot);
        }

        // Core reads the list, by the editor's rules (#574).
        internal static unsafe LiberaFxRenderTargetSlotDefinition[] Parse(string json)
        {
            var text = Encoding.UTF8.GetBytes(json);
            var records = stackalloc NativeRenderTargetSlot[MaximumSlots];
            records[0].structSize = (uint)sizeof(NativeRenderTargetSlot);
            var message = stackalloc byte[1024];
            int result;
            uint count;
            fixed (byte* bytes = text) result = NativeDescriptions.libera_render_target_slots_read(bytes, (ulong)text.Length, records, MaximumSlots, out count, message, 1024);
            if (result != 0)
            {
                var error = NativeDescriptions.Message(message);
                throw new InvalidOperationException(error.Length > 0 ? error : "The render target slot list cannot be read (" + (NativeResult)result + ").");
            }
            var slots = new LiberaFxRenderTargetSlotDefinition[count];
            for (var index = 0; index < slots.Length; ++index)
            {
                ref var slot = ref records[index];
                fixed (byte* name = slot.name)
                    slots[index] = new LiberaFxRenderTargetSlotDefinition
                    {
                        Name = NativeDescriptions.Message(name), Blend = (LiberaFxRenderTargetBlend)(slot.blend - 1),
                        Clear = new Color(slot.clear[0], slot.clear[1], slot.clear[2], slot.clear[3]),
                        KeepWhileInUse = slot.inUse != 0, DepthTest = slot.depthTest != 0, UsedChannels = (int)slot.usedChannels,
                        Format = slot.format == 0 ? GraphicsFormat.R16G16_SFloat : GraphicsFormat.R16G16B16A16_SFloat
                    };
            }
            return slots;
        }
    }
}
