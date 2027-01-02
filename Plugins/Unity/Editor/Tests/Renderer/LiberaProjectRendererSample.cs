// The renderer of docs/site/project-renderers.md, which shows this code: Tools/Test-DocumentationLinks.py compares them.
using LiberaFx.Unity;
using UnityEngine;

sealed class Rings : ILiberaRenderer
{
    readonly Transform[] items = new Transform[64];

    public void Begin(LiberaRendererSetup setup)
    {
        for (var index = 0; index < items.Length; ++index)
        {
            items[index] = GameObject.CreatePrimitive(PrimitiveType.Sphere).transform;
            items[index].SetParent(setup.Parent, false);
            if (setup.Material) items[index].GetComponent<Renderer>().sharedMaterial = setup.Material;
        }
    }

    public void Draw(LiberaRendererFrame frame)
    {
        var places = frame.Count > 0 ? frame.Column<Vector3>("position") : default;
        for (var index = 0; index < items.Length; ++index)
        {
            items[index].gameObject.SetActive(index < frame.Count);
            if (index < frame.Count) items[index].localPosition = places[index];
        }
    }

    public void End() { }

    [RuntimeInitializeOnLoadMethod(RuntimeInitializeLoadType.BeforeSceneLoad)]
    static void Register() => LiberaRenderers.Register("studio.renderers.fx/Rings",
        "7d0a3c52-5b1e-4c55-9a0e-3f6f2b8f4a11", () => new Rings());
}
