#version 440
layout(location=0) in vec4 vertex;
layout(location=1) in vec2 texCoord;
layout(location=0) out vec2 vUv;
layout(std140,binding=0) uniform Block {
    mat4 matrix;
    vec4 viewport;
    vec4 audio;
    vec4 base;
    vec4 sceneInfo;
    vec4 controls[2];
    vec4 signalData[256];
    vec4 clockTime;
    vec4 peaks;
    vec4 stereo[128];
} ub;
void main() {
    gl_Position=ub.matrix*vertex;
    vUv=texCoord;
}
