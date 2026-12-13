R"(
// Screen derivatives of the filtered color map approximate surface relief.
// Project the slope into the surface tangent plane without requiring tangents.
float3 reliefNormal(V v,float3 normal,float3 texel,float height) {
    float3 dx=dfdx(v.delta),dy=dfdy(v.delta);
    float3 u=cross(dy,normal),w=cross(normal,dx);
    float det=dot(dx,u);
    float value=dot(texel,float3(.2126,.7152,.0722));
    float3 slope=(dfdx(value)*u+dfdy(value)*w)*sign(det)/max(abs(det),1e-8f);
    // Bound steep edges and fade distant detail to avoid sparkling in motion.
    float fade=1-smoothstep(.04f,.28f,max(length(dx),length(dy)));
    slope*=height;
    return unitVector(normal-slope*(fade*min(1.f,.23f*rsqrt(max(dot(slope,slope),1e-8f)))));
}
float3 terrainLight(float3 n,float3 eye,float3 l,float rough,float mask) {
    float3 h=unitVector(l+eye);
    float nl=saturate(dot(n,l)),nv=saturate(dot(n,eye)),nh=saturate(dot(n,h));
    float a2=rough*rough*rough*rough;
    float d=nh*nh*(a2-1)+1;
    float k=(rough+1)*(rough+1)*.125f;
    float f=.035f+.965f*powr(1-saturate(dot(eye,h)),5.f);
    float visibility=.25f/((nl*(1-k)+k)*(nv*(1-k)+k));
    return float3(nl*f*visibility*a2/(d*d)*mask);
}
)"
