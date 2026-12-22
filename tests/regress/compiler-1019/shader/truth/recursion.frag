// Direct recursion through a prototype.
in vec2 vUV;
out vec4 fColor;
float f(float x);
float f(float x) { return x < 0.5 ? x : f(x - 1.0); }
void main() { fColor = vec4(f(vUV.x)); }
