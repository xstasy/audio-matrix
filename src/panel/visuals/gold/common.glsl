#version 440
// World xy is normalized with the origin at the upper left. Positive Z rises
// towards the camera. Input textures follow that convention on all backends.
layout(std140, binding=0) uniform Block {
    vec4 clock;    // time, step, initialization, frame index
    vec4 audio;    // level, bass, mid, treble
    vec4 pulse;    // beat envelope, drop inlet (0=none, 1..3), stereo peaks
    vec4 view;     // output aspect, zoom, brightness, inverted framebuffer
    vec4 tint;
    vec4 vortices; // whirlpool and updraft in world coordinates
    vec4 second;
    vec4 third;
    vec4 material; // marbling, field width and height, camera travel
    vec4 lens;     // focus distance from cover, aperture, output width and height
    vec4 scene;    // landscape profile, vertical relief, drop driver, reserved
    vec4 controls[4];
} ub;
const ivec3 GRID = ivec3(256,144,28);
const int PARTICLES = 786432;
struct Particle { vec4 pos; vec4 motion; vec4 paint; };
// Thin-lens defocus in fractions of the frame height, positive on the
// camera side of the focal plane. Optical distances include the gap above
// the cover. The nearer an object gets to the lens, the larger its disk.
float defocusAt(float height) {
    float distance=1.-height;
    float ratio=ub.view.x*(9./16.);
    float magnification=ub.view.y*min(1.,ratio);
    return .021*ub.lens.y*magnification*(ub.lens.x-distance)/(.91+distance);
}
int landscape() { return int(ub.scene.x+.5); }
float param(int i) { return ub.controls[i/4][i%4]; }
vec2 worldUV(vec2 uv) {
    float ratio = ub.view.x * (9.0/16.0);
    vec2 span = max(vec2(1.0), vec2(ratio, 1.0/ratio));
    return .5 + (uv-.5) * span * (.70/ub.view.y);
}
// The oil keeps its world coordinates as we reveal a wider landscape.
vec2 terrainSpan() {
    return max(vec2(1.),(worldUV(vec2(1.))-.5)*2.+.025);
}
vec2 terrainUV(vec2 p) {
    return .5+(p-.5)/terrainSpan();
}
vec2 screenUV(vec2 uv) {
    return vec2(uv.x, ub.view.w > .5 ? 1.-uv.y : uv.y);
}
