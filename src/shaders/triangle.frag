#version 450

layout(location = 0) out vec4 pixel;

layout(push_constant) uniform TriangleColor {
    vec4 rgba;
} triangle;

void main()
{
    pixel = triangle.rgba;
}
