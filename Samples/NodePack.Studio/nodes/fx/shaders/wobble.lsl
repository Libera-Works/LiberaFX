// A slow wave with a faster, smaller one on top: from -1 to 1.
float StudioWobble(float time, float speed)
{
    float t = time * speed;
    return (2.0 * sin(t) + sin(t * 2.3)) / 3.0;
}
