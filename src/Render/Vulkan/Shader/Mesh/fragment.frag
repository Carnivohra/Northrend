#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

layout(constant_id = 0) const uint blendMode = 0;

#include "frame.glsl"

layout(set = 1, binding = 0) uniform sampler2D textures[64];

layout(push_constant) uniform Material {
	uint shader;
	uint blendMode; // The pipeline specializes this field.
	uint flags;
	uint textureCount;
	uint indexedTextures;
}
material;

layout(location = 0) in vec2 objectCoordinates;
layout(location = 1) in vec3 worldNormal;
layout(location = 2) flat in uint objectTexture;
layout(location = 3) in vec3 eyeOffset;
layout(location = 0) out vec4 fragmentColor;

void main() {
	vec4 albedo;

	if (blendMode <= 1 && material.indexedTextures != 0) {
		albedo = textureGrad(textures[nonuniformEXT(objectTexture)], objectCoordinates, dFdx(objectCoordinates),
			dFdy(objectCoordinates));
	} else {
		albedo = texture(textures[0], objectCoordinates);
	}

	if (material.shader == 6 && material.textureCount > 1) {
		const vec4 layer = texture(textures[1], objectCoordinates);
		albedo = mix(albedo, layer, layer.a);
	}

	if (blendMode == 1 && albedo.a < 0.5) {
		discard;
	}

	if (blendMode == 0 || material.shader == 4) {
		albedo.a = 1.0;
	}

	const float diffuse = max(dot(normalize(worldNormal), -frame.directionAmbient.xyz), 0.0);
	const float illumination = (material.flags & 1) != 0 ? 1.0 :
														   frame.directionAmbient.w + diffuse * frame.colorIntensity.w;
	const float fade = horizonFade(length(eyeOffset));
	vec3 target = frame.horizon.rgb;

	// Fade effects toward the neutral color of their framebuffer blend operation.
	if (blendMode == 3 || blendMode == 6 || blendMode == 7 || blendMode == 10) {
		target = vec3(0.0);
	} else if (blendMode == 4 || blendMode == 5) {
		target = vec3(blendMode == 4 ? 1.0 : 0.5);
	} else if (blendMode == 8 || blendMode == 9) {
		albedo.a = mix(albedo.a, blendMode == 8 ? 0.0 : 1.0, fade);
	}

	fragmentColor = vec4(mix(albedo.rgb * frame.colorIntensity.rgb * illumination, target, fade), albedo.a);
}
