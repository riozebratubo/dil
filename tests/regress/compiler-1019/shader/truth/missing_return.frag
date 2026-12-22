// A non-void function without a return on every path.
in vec2 vUV;
out vec4 fColor;
float f(float x) { if (x > 0.5) return 1.0; }
void main() { fColor = vec4(f(vUV.x)); }
