layout(location=0) in vec2 local;
layout(location=1) in vec4 payload;
layout(location=2) in vec4 dye;
layout(location=3) in vec4 flake;
layout(location=4) in vec3 bokeh;
layout(location=0) out vec4 fragment;
layout(location=1) out vec4 low;
layout(location=2) out vec4 high;
layout(location=3) out vec4 flecks;
void main() {
    float r2=dot(local,local);
    fragment=payload*max(0.,exp(-4.*r2)-.018);
    vec4 deposit=vec4(dye.rgb*fragment.r,fragment.g);
    high=deposit*dye.w;
    low=deposit-high;
    // Bevel the corners of a narrow reflective face. No circular point
    // sprites in the focused paint, even in a slow or stationary current.
    vec2 edge=abs(flake.xy);
    float bevel=max(max(edge.x,edge.y),.73*(edge.x+edge.y));
    float face=1.-smoothstep(.04,.98,bevel);
    fragment.b*=.17+1.6*face*flake.z;
    float d=dot(bokeh.xy,bokeh.xy);
    float halo=bokeh.z*(1.-smoothstep(.54,1.,d))*(.61+.25*d);
    flecks=vec4(dye.rgb*halo,face*flake.w);
}
