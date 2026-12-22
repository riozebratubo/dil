// A const GLOBAL initialised from a uniform.
in vec2 vUV;
out vec4 fColor;
uniform float u;
const float k = u * 2.0;
void main() { fColor = vec4(k); }
