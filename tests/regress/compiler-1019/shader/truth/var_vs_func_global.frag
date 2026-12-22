// A global variable and a function with one name at module scope.
in vec2 vUV;
out vec4 fColor;
float k = 1.0;
float k(float x) { return x + 1.0; }
void main() { fColor = vec4(k(vUV.x) * k); }
