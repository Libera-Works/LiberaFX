// Which particles within the radius may be neighbours: all. gpu-topology has this, and GpuTopologyJoins.lsl is for the topologies that
// ask for more (#524). Each rule that looks for neighbours asks it, in its search and for its links.
// Portable Libera shader source: see docs/design/shader-sdk.md.

bool LiberaTopologyMayJoin(uint a, uint b, float d)
{
    return true;
}
