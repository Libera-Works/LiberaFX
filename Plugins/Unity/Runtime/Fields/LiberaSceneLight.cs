using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace LiberaFx.Unity
{
    /// <summary>
    /// The main light of a Unity scene, for a lit Fluid 3D (docs/design/fluid-3d-light.md §4) and the Scene Light card (#529), taken once per frame: the Sun Source
    /// of the Lighting settings, else the brightest directional light, and the mean colour of the ambient probe. A render
    /// pipeline whose light has other units gives nothing: the fluid's own light is used and the log says so once.
    /// </summary>
    internal static unsafe class LiberaSceneLight
    {
        // Without a Sun Source the scene is searched for lights, at most this often; between the searches the known ones are compared.
        const int SearchFrames = 15;
        static readonly List<Light> lights = new List<Light>();
        static int frame = -1, searched = -SearchFrames;
        static NativeSceneLight value;
        static bool told;

        [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.SubsystemRegistration)]
        static void Reset()
        {
            lights.Clear();
            frame = -1;
            searched = -SearchFrames;
            told = false;
        }

        /// <summary>Towards is in world axes. chosen: this light and no other; switched off it gives none.</summary>
        internal static NativeSceneLight Read(Light chosen)
        {
            if (!Readable()) return default;
            if (frame != Time.frameCount || !Application.isPlaying)
            {
                frame = Time.frameCount;
                value = Find();
            }
            var result = value;
            if (chosen) Use(chosen, ref result);
            return result;
        }

        static bool Readable()
        {
            var pipeline = GraphicsSettings.currentRenderPipeline;
            if (!pipeline || pipeline.GetType().Name == "UniversalRenderPipelineAsset") return true;
            if (!told) Debug.Log("LIBERA FX: the light of " + pipeline.GetType().Name + " cannot be read. A Fluid 3D is lit by its own light, and a Scene Light card gives black.");
            told = true;
            return false;
        }

        static NativeSceneLight Find()
        {
            var result = new NativeSceneLight { known = 3 };
            // The constant part of the probe is its mean over all directions.
            var probe = RenderSettings.ambientProbe;
            for (var channel = 0; channel < 3; channel++) result.ambient[channel] = Mathf.Max(probe[channel, 0], 0);
            var sun = RenderSettings.sun;
            if (!Shines(sun)) sun = Brightest();
            Use(sun, ref result);
            return result;
        }

        static Light Brightest()
        {
            if (Time.frameCount - searched >= SearchFrames || !Application.isPlaying || lights.Exists(light => !light))
            {
                searched = Time.frameCount;
                lights.Clear();
                foreach (var light in Object.FindObjectsByType<Light>(FindObjectsInactive.Include, FindObjectsSortMode.None))
                    if (light.type == LightType.Directional) lights.Add(light);
            }
            Light best = null;
            foreach (var light in lights)
                if (Shines(light) && (!best || Shown(light).maxColorComponent > Shown(best).maxColorComponent)) best = light;
            return best;
        }

        static bool Shines(Light light) => light && light.isActiveAndEnabled && light.type == LightType.Directional && light.intensity > 0;

        // What a white matte surface that faces the light shows, in the project's working colour space.
        static Color Shown(Light light)
        {
            var linear = QualitySettings.activeColorSpace == ColorSpace.Linear;
            var color = linear && GraphicsSettings.lightsUseLinearIntensity ? light.color.linear * light.intensity
                : linear ? (light.color * light.intensity).linear : light.color * light.intensity;
            if (light.useColorTemperature && GraphicsSettings.lightsUseColorTemperature)
                color *= Mathf.CorrelatedColorTemperatureToRGB(light.colorTemperature);
            return color;
        }

        static void Use(Light light, ref NativeSceneLight result)
        {
            var color = Shines(light) ? Shown(light) : Color.black;
            var towards = light ? -light.transform.forward : Vector3.up;
            for (var axis = 0; axis < 3; axis++)
            {
                result.sun[axis] = color[axis];
                result.towards[axis] = towards[axis];
            }
        }
    }
}
