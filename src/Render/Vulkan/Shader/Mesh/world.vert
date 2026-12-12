#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 textureCoordinates;
layout(location = 3) in uvec4 textureIndices;
layout(location = 4) in uint materialData;

layout(location = 0) out vec3 worldNormal;
layout(location = 1) out vec2 terrainCoordinates;
layout(location = 2) flat out uvec4 terrainTextures;
layout(location = 3) flat out uint terrainMaterial;
layout(location = 4) out vec3 eyeOffset;

void main() {
	eyeOffset = position - frame.eye.xyz;
	gl_Position = frame.viewProjection * vec4(position, 1.0);

	worldNormal = normal;
	terrainCoordinates = textureCoordinates;
	terrainTextures = textureIndices;
	terrainMaterial = materialData;
}
