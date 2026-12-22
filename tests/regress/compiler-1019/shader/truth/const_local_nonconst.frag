// A const LOCAL initialised from a non-constant.
in vec2 vUV;
out vec4 fColor;
void main() { const float m = vUV.x * 2.0; fColor = vec4(m); }
