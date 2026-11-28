#version 330 core
layout (location = 0) in vec3 aPos;
layout (location = 1) in vec3 aNormal;
layout (location = 2) in vec2 aUV;
layout (location = 3) in float aSurface;

out vec3 FragPos;
out vec3 Normal;
out vec2 UV;
out float Surface;
out vec3 WorldPos;

uniform mat4 model;
uniform mat4 view;
uniform mat4 projection;

void main()
{
    WorldPos = (model * vec4(aPos, 1.0)).xyz;
    FragPos = WorldPos;
    Normal = mat3(transpose(inverse(model))) * aNormal;
    UV = aUV;
    Surface = aSurface;
    gl_Position = projection * view * vec4(FragPos, 1.0);
}
