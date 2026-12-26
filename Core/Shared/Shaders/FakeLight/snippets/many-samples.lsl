// With several samples a pixel: the four neighbours show where two surfaces meet. The samples of such a pixel take the light of the
// nearer or of the farther one, and the depth test, which looks at each sample, tells which.
struct LiberaFakeLightSides
{
    int2 nearer;
    int2 farther;
    float between; // a stored depth between the two
    bool edge;
};

LiberaFakeLightSides LiberaFakeLightLook(float2 uv)
{
    int2 last = int2(LIBERA_CONST(Screen).xy) - int2(1, 1);
    int2 pixel = int2(uv * LIBERA_CONST(Screen).xy);
    float depth = LIBERA_LOAD(SceneDepth, pixel).x;
    float here = LiberaFakeLightDistance(depth);
    LiberaFakeLightSides sides;
    sides.nearer = pixel;
    sides.farther = pixel;
    float nearest = here;
    float farthest = here;
    float nearDepth = depth;
    float farDepth = depth;
    // A flat surface is straight in 1 / distance (in distance for an orthographic camera).
    bool flatView = LIBERA_CONST(DepthRead).z > 0.5;
    float straight = flatView ? here : 1.0 / here;
    float2 bend = float2(-2.0 * straight, -2.0 * straight);
    for (int index = 0; index < 4; ++index)
    {
        int side = (index % 2) * 2 - 1;
        int2 at = pixel + (index < 2 ? int2(side, 0) : int2(0, side));
        at = int2(clamp(at.x, 0, last.x), clamp(at.y, 0, last.y));
        float stored = LIBERA_LOAD(SceneDepth, at).x;
        float there = LiberaFakeLightDistance(stored);
        float value = flatView ? there : 1.0 / there;
        if (index < 2) bend.x += value;
        else bend.y += value;
        if (there < nearest)
        {
            nearest = there;
            nearDepth = stored;
            sides.nearer = at;
        }
        if (there > farthest)
        {
            farthest = there;
            farDepth = stored;
            sides.farther = at;
        }
    }
    sides.edge = max(abs(bend.x), abs(bend.y)) > 0.02 * straight;
    sides.between = 0.5 * (nearDepth + farDepth);
    return sides;
}

ResolveNearVaryings ResolveNearVertexMain(uint vertexId)
{
    ResolveVaryings whole = ResolveVertexMain(vertexId);
    ResolveNearVaryings result;
    result.position = whole.position;
    result.uv = whole.uv;
    return result;
}

// Away from an edge every sample passes: the depth is then the farthest one.
float ResolveNearPixelDepth(ResolveNearVaryings varyings)
{
    LiberaFakeLightSides sides = LiberaFakeLightLook(varyings.uv);
    float4 read = LIBERA_CONST(DepthRead);
    return sides.edge ? sides.between : ((read.x > 0.0) == (read.z > 0.5) ? 1.0 : 0.0);
}

float4 ResolveNearPixelMain(ResolveNearVaryings varyings)
{
    LiberaFakeLightSides sides = LiberaFakeLightLook(varyings.uv);
    return LiberaFakeLightAdded(sides.edge ? sides.nearer : int2(varyings.uv * LIBERA_CONST(Screen).xy));
}

ResolveFarVaryings ResolveFarVertexMain(uint vertexId)
{
    ResolveVaryings whole = ResolveVertexMain(vertexId);
    ResolveFarVaryings result;
    result.position = whole.position;
    result.uv = whole.uv;
    return result;
}

float ResolveFarPixelDepth(ResolveFarVaryings varyings)
{
    return LiberaFakeLightLook(varyings.uv).between;
}

float4 ResolveFarPixelMain(ResolveFarVaryings varyings)
{
    LiberaFakeLightSides sides = LiberaFakeLightLook(varyings.uv);
    if (!sides.edge) LIBERA_DISCARD;
    return LiberaFakeLightAdded(sides.farther);
}
