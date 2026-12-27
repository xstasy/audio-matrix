
void main() {
    t=ub.viewport.y;
    resolution=ub.viewport.zw;
    level=ub.audio.x;
    bass=ub.audio.y;
    mid=ub.audio.z;
    high=ub.audio.w;
    tint=ub.base.rgb;
    beat=ub.base.w;
    vec2 uv=(vUv-.5)/ub.sceneInfo.y+.5;
    vec2 p=(uv*2.-1.)*vec2(resolution.x/resolution.y,-1.);
    vec3 col=scene(p,uv,int(ub.sceneInfo.x));
    fragColor=vec4(clamp(col*ub.sceneInfo.z,0.,1.),1.)*ub.viewport.x;
}
