using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;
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
        /// <summary>The post-process that reads the slot (builtin:distortion-composite), or empty.</summary>
        public string Consumer { get; internal set; } = "";
        /// <summary>1 + the last channel that carries a label (R and G only: 2).</summary>
        public int UsedChannels { get; internal set; }
    }

    /// <summary>
    /// Render target slots at runtime (docs/design/post-process.md §1.3, §2.1, #112). The project's slot definitions
    /// ship as Resources/LiberaRenderTargets.json (a copy of the editor's default slot list); SetSlotDefinitions
    /// replaces them with a project's own list. The game owns the textures: each slot is bound to a per-camera texture
    /// of a format and resolution scale (RegisterRenderTargetFormat) or copied into the game's RenderTexture after
    /// every camera (RegisterRenderTarget). With AutoCreateDefaultSlots (on by default) every slot is bound to a
    /// camera-sized texture (RG16F when only R and G carry labels, else RGBA16F). An unbound slot is skipped: its
    /// renderers and its consumer do nothing. Sprites under a Render Texture target draw into these textures after
    /// the scene's translucency (built-in: a camera command buffer; URP: LiberaFxPostProcessFeature); the Distortion
    /// slot's consumer is the post-process composite (LiberaFxPostProcess).
    /// </summary>
#if UNITY_6000_5_OR_NEWER
    [global::Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
    public static partial class LiberaFxRenderTargetSlots
    {
        public const string DistortionComposite = "builtin:distortion-composite";
        public const int MaximumSlots = 8;

        sealed class Binding
        {
            internal GraphicsFormat format;
            internal float scale = 1;
            internal RenderTexture game;
            internal bool automatic;
        }

        [Serializable] sealed class ChannelJson { public string label; public string range; }
        [Serializable] sealed class SlotJson
        {
            public string name;
            public ChannelJson[] channels;
            public string blend;
            public float[] clear;
            public string clearMode;
            public bool depthTest = true;
            public string consumer;
        }
        [Serializable] sealed class FileJson { public SlotJson[] defaultSlots; public SlotJson[] slots; public SlotJson[] renderTargetSlots; }

        static LiberaFxRenderTargetSlotDefinition[] definitions;
        static readonly Dictionary<string, Binding> bindings = new Dictionary<string, Binding>(StringComparer.Ordinal);
        static bool bindingsInitialized, autoCreate = true;

        /// <summary>The project's slots: Resources/LiberaRenderTargets.json unless SetSlotDefinitions replaced them.</summary>
        public static IReadOnlyList<LiberaFxRenderTargetSlotDefinition> Slots
        {
            get
            {
                if (definitions == null)
                {
                    var file = Resources.Load<TextAsset>("LiberaRenderTargets");
                    try { definitions = file ? Parse(file.text) : Array.Empty<LiberaFxRenderTargetSlotDefinition>(); }
                    catch (Exception error)
                    {
                        Debug.LogError("LiberaFX: invalid render target slot definitions (Resources/LiberaRenderTargets.json): " + error.Message);
                        definitions = Array.Empty<LiberaFxRenderTargetSlotDefinition>();
                    }
                    if (!file) Debug.LogError("LiberaFX: Resources/LiberaRenderTargets.json is missing; no render target slot is defined.");
                }
                return definitions;
            }
        }

        /// <summary>
        /// Replaces the slot definitions with a project's own: the editor's project.lfxsettings ("renderTargetSlots",
        /// #216), RenderTargets.json ("defaultSlots"), an object with "slots", or a slot array. null restores the
        /// shipped defaults.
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
            if (Find(slot) == null || format == GraphicsFormat.None || float.IsNaN(resolutionScale) || resolutionScale <= 0 ||
                !SystemInfo.IsFormatSupported(format, FormatUsage.Render))
                return false;
            Unbind(slot);
            bindings[slot] = new Binding { format = format, scale = Mathf.Clamp(resolutionScale, 0.0625f, 1) };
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

        /// <summary>The slot is skipped: its renderers and its consumer do nothing.</summary>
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
                var format = slot.UsedChannels <= 2 ? GraphicsFormat.R16G16_SFloat : GraphicsFormat.R16G16B16A16_SFloat;
                if (!SystemInfo.IsFormatSupported(format, FormatUsage.Render)) format = GraphicsFormat.R16G16B16A16_SFloat;
                bindings[slot.Name] = new Binding { format = format, automatic = true };
            }
        }

        static void Unbind(string slot)
        {
            if (slot == null || !bindings.Remove(slot)) return;
            LiberaFxRenderTargetDraw.ReleaseCameraTextures(slot);
        }

        internal static LiberaFxRenderTargetSlotDefinition[] Parse(string json)
        {
            if (string.IsNullOrWhiteSpace(json)) throw new InvalidOperationException("The render target slot list is empty.");
            var text = json.TrimStart();
            var file = JsonUtility.FromJson<FileJson>(text.StartsWith("[", StringComparison.Ordinal) ? "{\"slots\":" + json + "}" : json);
            var slots = file?.renderTargetSlots ?? file?.slots ?? file?.defaultSlots ??
                throw new InvalidOperationException("No slot list (renderTargetSlots, defaultSlots or slots).");
            if (slots.Length > MaximumSlots) throw new InvalidOperationException("At most " + MaximumSlots + " render target slots.");
            var result = new List<LiberaFxRenderTargetSlotDefinition>();
            foreach (var slot in slots)
            {
                var name = slot?.name ?? "";
                if (name.Length > 64 || !Regex.IsMatch(name, "^[A-Za-z][A-Za-z0-9_]*$"))
                    throw new InvalidOperationException("A render target slot name starts with a letter and has only letters, digits and '_' (at most 64).");
                if (result.Any(item => item.Name == name)) throw new InvalidOperationException("Render target slot '" + name + "' is defined twice.");
                if (slot.channels == null || slot.channels.Length != 4)
                    throw new InvalidOperationException("Render target slot '" + name + "' needs four channels (R, G, B, A).");
                var used = 0;
                for (var index = 0; index < 4; ++index)
                {
                    var channel = slot.channels[index];
                    if (channel == null || !string.IsNullOrEmpty(channel.range) && channel.range != "signed" && channel.range != "unit")
                        throw new InvalidOperationException("Render target slot '" + name + "': each channel is signed or unit.");
                    if (!string.IsNullOrEmpty(channel.label)) used = index + 1;
                }
                if (!TryParseBlend(slot.blend, out var blend))
                    throw new InvalidOperationException("Render target slot '" + name + "' blends Add, Max, Alpha or Multiply.");
                var mode = string.IsNullOrEmpty(slot.clearMode) ? "EveryFrame" : slot.clearMode;
                if (mode != "EveryFrame" && mode != "InUse")
                    throw new InvalidOperationException("Render target slot '" + name + "' clears EveryFrame or InUse.");
                if (slot.clear == null || slot.clear.Length != 4 || slot.clear.Any(value => float.IsNaN(value) || Math.Abs(value) > 65504))
                    throw new InvalidOperationException("Render target slot '" + name + "' needs a finite RGBA clear value.");
                var consumer = slot.consumer ?? "";
                if (consumer.Length != 0 && consumer != DistortionComposite)
                    throw new InvalidOperationException("Render target slot '" + name + "': unknown consumer '" + consumer + "'. Known: " + DistortionComposite + ".");
                result.Add(new LiberaFxRenderTargetSlotDefinition
                {
                    Name = name, Blend = blend, Clear = new Color(slot.clear[0], slot.clear[1], slot.clear[2], slot.clear[3]),
                    KeepWhileInUse = mode == "InUse", DepthTest = slot.depthTest, Consumer = consumer, UsedChannels = used
                });
            }
            return result.ToArray();
        }

        /// <summary>A package or slot blend name: Add, Max, Alpha or Multiply.</summary>
        internal static bool TryParseBlend(string name, out LiberaFxRenderTargetBlend blend)
        {
            switch (name)
            {
                case "Add": blend = LiberaFxRenderTargetBlend.Add; return true;
                case "Max": blend = LiberaFxRenderTargetBlend.Max; return true;
                case "Alpha": blend = LiberaFxRenderTargetBlend.Alpha; return true;
                case "Multiply": blend = LiberaFxRenderTargetBlend.Multiply; return true;
                default: blend = LiberaFxRenderTargetBlend.Add; return false;
            }
        }
    }
}
