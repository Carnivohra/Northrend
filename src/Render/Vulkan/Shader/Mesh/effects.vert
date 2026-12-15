#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"
#include "material.glsl"

layout(std430, set = 1, binding = 3) readonly buffer MeshEffects { vec4 rows[]; };
layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;
layout(location = 3) in mat4 transform;
layout(location = 7) in uint textureSlot;
layout(location = 8) in uint packedUV;

layout(location = 0) out vec2 objectCoordinates;
layout(location = 1) out vec3 worldNormal;
layout(location = 2) flat out uint objectTexture;
layout(location = 3) out vec3 eyeOffset;
layout(location = 4) out vec2 secondCoordinates;
layout(location = 5) flat out vec4 tint;

vec3 unit(vec3 v, vec3 fallback) {
	return dot(v,v) > 1e-12 ? normalize(v) : fallback;
}

mat4 billboard(mat4 bone, mat3 local, vec4 pivot, mat3 camera) {
	vec3 center = (bone * vec4(pivot.xyz, 1)).xyz;
	vec3 scale = vec3(length(bone[0].xyz), length(bone[1].xyz), length(bone[2].xyz));
	mat3 axes;
	if (pivot.w == 8.0) {
		axes = mat3(-camera[2], camera[0], camera[1]) *
			mat3(unit(local[0], vec3(1,0,0)), unit(local[1], vec3(0,1,0)), unit(local[2], vec3(0,0,1)));
	} else {
		int axis = pivot.w == 16.0 ? 0 : pivot.w == 32.0 ? 1 : 2;
		vec3 fixedAxis = unit(bone[axis].xyz, camera[1]);
		vec3 side = unit(cross(fixedAxis, camera[2]), camera[0]);
		if (axis == 0) {
			axes = mat3(fixedAxis, side, cross(side, fixedAxis));
		} else if (axis == 1) {
			axes = mat3(-side, fixedAxis, cross(fixedAxis, -side));
		} else {
			axes = mat3(cross(fixedAxis, side), side, fixedAxis);
		}
	}

	axes[0] *= scale.x;
	axes[1] *= scale.y;
	axes[2] *= scale.z;
	mat4 result = mat4(axes);
	result[3] = vec4(center - axes * pivot.xyz, 1);
	return result;
}

mat4 skinMatrix(mat3 camera) {
	uvec3 offsets = uvec3(rows[material.skin - 1u].xyz);
	uvec4 influence = uvec4(rows[offsets.z + (textureSlot >> 8)]);
	mat4 blend = mat4(0);
	uint total = 0u;
	for (int j = 0; j < 4; ++j) {
		uint weight = influence[j] & 255u;
		if (weight == 0u) {
			continue;
		}
		uint bone = influence[j] >> 8;
		uvec2 path = uvec2(rows[offsets.y + 2u * bone + 1u].xy);
		mat4 pose = transform;
		for (uint k = 0u; k < path.y; ++k) {
			uint index = uint(rows[path.x + k / 4u][k % 4u]);
			uint start = offsets.x + index * 4u;
			mat4 local = mat4(rows[start], rows[start+1], rows[start+2], rows[start+3]);
			pose *= local;
			vec4 pivot = rows[offsets.y + index * 2u];
			if (pivot.w != 0.0) {
				pose = billboard(pose, mat3(local), pivot, camera);
			}
		}
		blend += pose * float(weight);
		total += weight;
	}
	return total == 0u ? transform : blend / float(total);
}

vec2 coordinates(uint stage, mat3 camera) {
	uint selector = (material.shader >> (3u + stage * 5u)) & 3u;
	vec2 result = uv;
	if (selector == 1u) {
		result = unpackHalf2x16(packedUV);
	} else if (selector == 2u) {
		vec3 r = reflect(unit(eyeOffset, -camera[2]), worldNormal) * camera;
		result = r.xy * vec2(0.5, -0.5) / max(length(r + vec3(0,0,1)), 1e-5) + 0.5;
	}
	if (material.layer != 0u) {
		uint offset = (material.layer - 1u) * 5u + stage * 2u;
		vec3 p = vec3(result, 1);
		result = vec2(dot(rows[offset].xyz, p), dot(rows[offset+1].xyz, p));
	}
	return result;
}

void main() {
	mat3 camera = mat3(frame.right.xyz, frame.up.xyz, cross(frame.right.xyz, frame.up.xyz));
	mat4 pose = material.skin != 0u ? skinMatrix(camera) : transform;
	vec4 world = pose * vec4(position, 1);
	eyeOffset = world.xyz - frame.eye.xyz;
	gl_Position = frame.viewProjection * world;
	mat3 basis = mat3(pose);
	worldNormal = unit(abs(determinant(basis)) > 1e-8 ? transpose(inverse(basis)) * normal : normal, vec3(0,0,1));
	objectTexture = textureSlot & 255u;
	objectCoordinates = coordinates(0u, camera);
	secondCoordinates = coordinates(1u, camera);
	tint = material.layer != 0u ? rows[(material.layer-1u)*5u+4u] : vec4(1);
}
