layout(std430,binding=1) readonly buffer Paint { Particle grains[]; };
layout(binding=2) uniform sampler2D lighting;
layout(location=0) out vec2 local;
layout(location=1) out vec4 payload;
void main() {
    Particle g=grains[gl_InstanceIndex];
    const vec2 corner[6]=vec2[](vec2(-1,-1),vec2(1,-1),vec2(-1,1),
                                vec2(-1,1),vec2(1,-1),vec2(1,1));
    local=corner[gl_VertexIndex];
    vec2 v=g.motion.xy*vec2(16./9.,1.);
    float speed=length(v);
    vec2 axis=speed>.0001 ? v/speed : vec2(1.,0.);
    float noise=fract(float(gl_InstanceIndex)*.618034);
    float scale=(.85+.45*noise)*param(15);
    vec2 offset=local.x*(1.5+min(speed*25.,7.))*axis
                +local.y*1.5*vec2(-axis.y,axis.x);
    vec2 p=g.pos.xy+offset*scale/vec2(1536.,864.);
    gl_Position=vec4(screenUV(p)*2.-1.,0.,1.);
    float yaw=radians(param(10));
    float angle=dot(axis,vec2(cos(yaw),sin(yaw)));
    float sparkle=sin(g.motion.w*(3.+noise*5.)+noise*34.+angle*3.);
    float glint=.105+.27*angle*angle+.63*pow(.5+.5*sparkle,5.);
    // Test the height of each grain before projecting it onto the river.
    // At the same pixel the lower current can still be entirely in shade.
    float barrier=textureLod(lighting,terrainUV(g.pos.xy),0.).r;
    float lit=mix(1.,smoothstep(-.012,.008,g.pos.z-barrier),param(9));
    payload=vec4(1.,g.pos.z,glint,lit)*g.pos.w;
}
