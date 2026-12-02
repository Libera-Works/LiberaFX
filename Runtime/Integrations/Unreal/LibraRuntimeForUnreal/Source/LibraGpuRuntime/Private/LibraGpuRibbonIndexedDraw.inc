// UE-only submission optimization. The portable mesh/Guard layouts do not change.
namespace LibraGpuPrivate
{
    static constexpr auto ribbonIndexedArgumentWords = 5u;
    static_assert(sizeof(FRHIDrawIndexedIndirectParameters) == ribbonIndexedArgumentWords * sizeof(uint32));
    static_assert(STRUCT_OFFSET(FRHIDrawIndexedIndirectParameters, IndexCountPerInstance) == 0);
    static_assert(STRUCT_OFFSET(FRHIDrawIndexedIndirectParameters, InstanceCount) == 4);
    static_assert(STRUCT_OFFSET(FRHIDrawIndexedIndirectParameters, StartIndexLocation) == 8);
    static_assert(STRUCT_OFFSET(FRHIDrawIndexedIndirectParameters, BaseVertexLocation) == 12);
    static_assert(STRUCT_OFFSET(FRHIDrawIndexedIndirectParameters, StartInstanceLocation) == 16);

    static uint32 ribbonDrawVertexCapacity(uint32 capacity, uint32 planes, uint32 profile, uint32 trailPoints)
    {
        if (capacity == 0 || capacity > 256 || (planes != 1 && planes != 2) || profile > 1 ||
            (trailPoints && (trailPoints < 2 || trailPoints > 8 || capacity > 64)))
        {
            return 0;
        }
        return capacity * (trailPoints ? trailPoints - 1 : 1) * 6 * planes * (profile ? 16 : 1);
    }

    static uint32 ribbonQuadVertexIndex(uint32 index)
    {
        // Existing triangle soup writes [A-, A+, B-, B-, A+, B+].
        // Reuse only exact duplicate outputs within ONE quad, never across
        // connected edges, UV seams, planes, components or generations.
        static constexpr auto corners = std::array<uint32, 6>{0, 1, 2, 2, 1, 5};
        return index - index % 6 + corners[index % 6];
    }

    static FRDGBufferRef createRibbonQuadIndices(FRDGBuilder& graph, uint32 vertexCapacity)
    {
        check(vertexCapacity && vertexCapacity % 6 == 0);
        auto indices = TArray<uint32>{};
        indices.SetNumUninitialized(vertexCapacity);
        for (auto index = 0u; index < vertexCapacity; ++index)
        {
            indices[index] = ribbonQuadVertexIndex(index);
        }
        auto desc = FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), vertexCapacity);
        desc.Usage = EBufferUsageFlags::Static | EBufferUsageFlags::IndexBuffer | EBufferUsageFlags::ShaderResource;
        const auto buffer = graph.CreateBuffer(desc, TEXT("Ribbon.QuadIndices"));
        // None copies into graph-owned upload storage. Never borrow this array.
        graph.QueueBufferUpload(buffer, indices.GetData(), indices.Num() * sizeof(uint32), ERDGInitialDataFlags::None);
        return buffer;
    }
}
