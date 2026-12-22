// normalize() of a float (genType says yes).
in vec2 vUV;
out vec4 fColor;
void main() { fColor = vec4(normalize(vUV.x)); }
