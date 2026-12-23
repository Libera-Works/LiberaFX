using LiberaFx.Nodes;

public sealed class StudioNodes : IGpuNodePack
{
    public void Register(IGpuPackRegistry registry) => registry.Lower(new Ripple(), "Ripple");

    private sealed class Ripple : IGpuLoweringHandler
    {
        public void Lower(IGpuKernelBuilder kernel, IReadOnlyList<GpuNodeView> nodes)
        {
            foreach (var node in nodes)
            {
                var sum = kernel.Constant(0);
                for (var wave = 1; wave <= 4; wave++)
                {
                    var scaled = kernel.Add("libera.nodes.gpu/Mul", node.Inputs[0], kernel.Constant(wave));
                    sum = kernel.Add("libera.nodes.gpu/Add", sum, kernel.Add("libera.nodes.gpu/Sin", scaled));
                }
                kernel.Replace(node, sum);
            }
        }
    }
}
