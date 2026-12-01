// PRIVATE adapter width ABI; same lanes/flags/math as Core and UE, not curve LUT.
StructuredBuffer<float4> WidthKeys;
uint Profile, WidthKeyCount, WidthWaveEnabled;
float WidthScale, WidthTime;
float4 WidthWave;
bool validWidthInput()
{
    uint n,s; WidthKeys.GetDimensions(n,s);
    if (Profile>1u || s!=16u) return false;
    if (Profile==0u) return WidthKeyCount==0u && WidthWaveEnabled==0u && n!=0u;
    if (WidthKeyCount==0u || WidthKeyCount>32u || n!=WidthKeyCount*2u ||
        !isfinite(WidthScale) || WidthScale<0 || WidthScale>10000 ||
        !isfinite(WidthTime) || WidthTime<0 || WidthWaveEnabled>1u) return false;
    float previous=-1;
    for (uint k=0u;k<WidthKeyCount;++k)
    {
        float4 a=WidthKeys[k*2u],b=WidthKeys[k*2u+1u];
        if (!all(isfinite(a)) || !all(isfinite(b)) || a.x<0 || a.x>1 || a.x<=previous ||
            a.y<0 || a.y>1e6 || abs(a.z)>1e6 || abs(a.w)>1e6 ||
            b.x<.01 || b.x>.99 || b.y<.01 || b.y>.99 || b.z<0 || b.z>2 ||
            floor(b.z)!=b.z || b.w<0 || b.w>3 || floor(b.w)!=b.w) return false;
        previous=a.x;
    }
    return WidthWaveEnabled==0u || (all(isfinite(WidthWave)) && WidthWave.x>=0 && WidthWave.x<=1 &&
        WidthWave.y>=0 && WidthWave.y<=2 && abs(WidthWave.z)<=10 && WidthWave.w>=0 && WidthWave.w<=1);
}
float widthCurve(float t)
{
    float4 first=WidthKeys[0],last=WidthKeys[(WidthKeyCount-1u)*2u];
    if (t<=first.x) return first.y;
    if (t>=last.x) return last.y;
    uint loKey=0u,hiKey=WidthKeyCount-1u;
    while (hiKey-loKey>1u)
    {
        uint middle=loKey+(hiKey-loKey)/2u;
        if (t<=WidthKeys[middle*2u].x) hiKey=middle; else loKey=middle;
    }
    float4 a=WidthKeys[loKey*2u],b=WidthKeys[hiKey*2u];
    float4 aw=WidthKeys[loKey*2u+1u],bw=WidthKeys[hiKey*2u+1u];
    float span=b.x-a.x,x=(t-a.x)/span;
    if (aw.z==0) return t<b.x?a.y:b.y;
    if (aw.z==1) return a.y+(b.y-a.y)*x;
    if ((uint(aw.w)&2u)!=0u && (uint(bw.w)&1u)!=0u)
        return (2*x*x*x-3*x*x+1)*a.y+(x*x*x-2*x*x+x)*span*a.w+
            (-2*x*x*x+3*x*x)*b.y+(x*x*x-x*x)*span*b.z;
    float w0=aw.y,w1=bw.x,x1=w0,x2=1-w1,low=0,high=1,u=x;
    for (uint iteration=0u;iteration<8u;++iteration)
    {
        float inv=1-u,bx=3*inv*inv*u*x1+3*inv*u*u*x2+u*u*u,error=bx-x;
        if (abs(error)<1e-9) break;
        if (error<0) low=u; else high=u;
        float dx=3*inv*inv*x1+6*inv*u*(x2-x1)+3*u*u*(1-x2);
        float next=dx>1e-9?u-error/dx:(low+high)*.5;
        u=next>low && next<high?next:(low+high)*.5;
    }
    float inv=1-u,y1=a.y+w0*span*a.w,y2=b.y-w1*span*b.z;
    return inv*inv*inv*a.y+3*inv*inv*u*y1+3*inv*u*u*y2+u*u*u*b.y;
}
bool profiledWidth(float particleWidth,float distance,out float width)
{
    width=0;
    float factor=widthCurve(distance);
    if (!isfinite(factor)) return false;
    factor=max(0,factor);
    if (WidthWaveEnabled!=0u)
    {
        float temporal=0,rate=WidthWave.z;
        if (rate!=0)
        {
            float period=1/abs(rate);
            temporal=isfinite(period)?fmod(WidthTime,period)*rate:WidthTime*rate;
        }
        float cycles=fmod(WidthWave.y*distance-temporal+WidthWave.w,1);
        float wave=1+WidthWave.x*sin(6.2831853071795864769*cycles);
        if (!isfinite(wave)) return false;
        factor*=max(0,wave);
    }
    width=(particleWidth*WidthScale)*factor;
    return isfinite(width) && width>=0;
}
