// Does GLSL let a local redeclare a parameter in the function's outer block?
in vec2 vUV;
out vec4 fColor;
float f(float x) { float x = 1.0; return x; }
void main() { fColor = vec4(f(vUV.x)); }
