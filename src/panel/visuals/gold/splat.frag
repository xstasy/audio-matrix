layout(location=0) in vec2 local;
layout(location=1) in vec4 payload;
layout(location=0) out vec4 fragment;
void main() {
    float r2=dot(local,local);
    fragment=payload*max(0.,exp(-4.*r2)-.018);
}
