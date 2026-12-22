// A prototype that is called but never defined (a LINK error in GL, not a
// compile error: glslc -S compiles one stage, so an "ok" here says nothing
// about linking; kept for the record).
in vec2 vUV;
out vec4 fColor;
float helper(float x);
void main() { fColor = vec4(helper(vUV.x)); }
