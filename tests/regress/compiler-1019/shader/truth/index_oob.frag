// A constant index past the end of a vector, and a negative one.
in vec2 vUV;
out vec4 fColor;
void main()
{
    vec3 v = vec3(vUV, 1.0);
    fColor = vec4(v[3], v[-1], 0.0, 1.0);
}
