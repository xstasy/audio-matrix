layout(std430,binding=1) readonly buffer Paint { Particle grains[]; };
layout(binding=2) uniform sampler2D lighting;
layout(binding=3) uniform sampler2D terrain;
layout(location=0) out vec2 local;
layout(location=1) out vec4 payload;
layout(location=2) out vec4 dye;
layout(location=3) out vec4 flake;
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
    vec2 radius=scale*vec2(1.5+min(speed*25.,7.),1.5);
    // The liquid footprint stretches with speed. A flake keeps its own
    // silhouette and focal blur as the oil turns and lifts it.
    float defocus=smoothstep(.52,.995,g.pos.z)*smoothstep(.70,.995,noise);
    float disc=scale*(.55+.33*noise+4.1*defocus);
    vec2 quad=max(radius,vec2(disc));
    vec2 offset=local.x*quad.x*axis+local.y*quad.y*vec2(-axis.y,axis.x);
    vec2 p=g.pos.xy+offset/vec2(1536.,864.);
    local*=quad/radius;
    gl_Position=vec4(screenUV(p)*2.-1.,0.,1.);
    float yaw=radians(param(10));
    float angle=dot(axis,vec2(cos(yaw),sin(yaw)));
    float sparkle=sin(g.motion.w*(3.+noise*5.)+noise*34.+angle*3.);
    float glint=.055+.095*angle*angle+1.25*pow(.5+.5*sparkle,18.);
    // Test the height of each grain before projecting it onto the river.
    // At the same pixel the lower current can still be entirely in shade.
    float barrier=textureLod(lighting,terrainUV(g.pos.xy),0.).r;
    float lit=mix(1.,smoothstep(-.012,.008,g.pos.z-barrier),param(9));
    flake=vec4(local*radius/disc,defocus,glint*g.pos.w*(.35+.65*lit));
    payload=vec4(1.,g.pos.z,glint,lit)*g.pos.w;
    float bed=textureLod(terrain,terrainUV(g.pos.xy),0.).r;
    dye=vec4(g.paint.rgb,smoothstep(.055,.205,g.pos.z-bed));
}
