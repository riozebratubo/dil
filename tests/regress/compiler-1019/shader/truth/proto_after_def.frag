// A prototype AFTER the definition (with another parameter name).
in vec2 vUV;
out vec4 fColor;
float f(float x) { return x * 2.0; }
float f(float y);
void main() { fColor = vec4(f(vUV.x)); }
