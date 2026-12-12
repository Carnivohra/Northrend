#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"

layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 textureCoordinates;
layout(location = 3) in mat4 transform;
layout(location = 7) in uint textureSlot;

layout(location = 0) out vec2 objectCoordinates;
layout(location = 1) out vec3 worldNormal;
layout(location = 2) flat out uint objectTexture;
layout(location = 3) out vec3 eyeOffset;

void main() {
	vec4 worldPosition = transform * vec4(position, 1.0);
	eyeOffset = worldPosition.xyz - frame.eye.xyz;
	gl_Position = frame.viewProjection * worldPosition;

	objectCoordinates = textureCoordinates;
	objectTexture = textureSlot;
	worldNormal = normalize(mat3(transform) * normal);
}
