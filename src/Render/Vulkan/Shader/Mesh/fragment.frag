#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

layout(constant_id = 0) const uint blendMode = 0;

#include "frame.glsl"

layout(set = 1, binding = 0) uniform sampler2D textures[64];

#include "material.glsl"

layout(location = 0) in vec2 objectCoordinates;
layout(location = 1) in vec3 worldNormal;
layout(location = 2) flat in uint objectTexture;
layout(location = 3) in vec3 eyeOffset;
#ifdef MESH_EFFECTS
layout(location = 4) in vec2 secondCoordinates;
layout(location = 5) flat in vec4 tint;
#endif
layout(location = 0) out vec4 fragmentColor;

void main() {
	vec4 albedo;

	if (blendMode <= 1 && material.indexedTextures != 0) {
		albedo = textureGrad(textures[nonuniformEXT(objectTexture)], objectCoordinates, dFdx(objectCoordinates),
			dFdy(objectCoordinates));
	} else {
		albedo = texture(textures[0], objectCoordinates);
	}

	const bool displayBlend = blendMode >= 2 && (material.shader & 0x20000u) != 0 && frame.horizon.w > 0.5;
	if (displayBlend) {
		albedo.rgb = displayColor(albedo.rgb);
	}

	if (material.shader == 6 && material.textureCount > 1) {
		const vec4 layer = texture(textures[1], objectCoordinates);
		albedo = mix(albedo, layer, layer.a);
	}

#ifdef MESH_EFFECTS
	const uint sourceBlend = (material.shader >> 10) & 7u;
	const uint firstOp = material.shader & 7u;
	if (firstOp == 2u || firstOp == 5u) {
		albedo.rgb = firstOp == 2u ? mix(albedo.rgb, tint.rgb, tint.a) : mix(tint.rgb, albedo.rgb, tint.a);
		albedo.a = tint.a;
	} else if (firstOp == 3u) {
		albedo += tint;
	} else {
		if (firstOp == 0u) {
			albedo.a = 1.0;
		}
		albedo *= tint * (firstOp == 4u ? 2.0 : 1.0);
	}
	if (material.textureCount > 1u && material.indexedTextures == 0u) {
		vec4 layer = texture(textures[1], secondCoordinates);
		if (displayBlend) {
			layer.rgb = displayColor(layer.rgb);
		}
		uint op = (material.shader >> 5) & 7u;
		if (op == 3u || op == 7u) {
			albedo.rgb += layer.rgb;
		} else if (op == 2u) {
			albedo.rgb = mix(albedo.rgb, layer.rgb, layer.a);
		} else {
			albedo.rgb *= layer.rgb * ((op == 4u || op == 6u) ? 2.0 : 1.0);
		}
		if (op == 1u || op == 4u) {
			albedo.a *= layer.a * (op == 4u ? 2.0 : 1.0);
		} else if (op == 3u) {
			albedo.a = min(albedo.a + layer.a, 1.0);
		}
	}
	if (sourceBlend == 1u && albedo.a < 0.5 * tint.a) {
		discard;
	}
	if (albedo.a < 1.0 / 255.0) {
		discard;
	}
#else
	if (blendMode == 1 && albedo.a < 0.5) {
		discard;
	}

#endif
	if (blendMode == 0 || material.shader == 4) {
		albedo.a = 1.0;
	}

	const float diffuse = max(dot(normalize(worldNormal), -frame.directionAmbient.xyz), 0.0);
	const float illumination = (material.flags & 1) != 0 ? 1.0 :
														   frame.directionAmbient.w + diffuse * frame.colorIntensity.w;
	const float fade = (material.shader & 0x20000u) != 0 && (material.flags & 2u) != 0 ? 0.0 : horizonFade(length(eyeOffset));
	vec3 target = frame.horizon.rgb;

	if (blendMode == 3 || blendMode == 6 || blendMode == 7 || blendMode == 10) {
		target = vec3(0.0);
	} else if (blendMode == 4 || blendMode == 5) {
		target = vec3(blendMode == 4 ? 1.0 : 0.5);
	} else if (blendMode == 8 || blendMode == 9) {
		albedo.a = mix(albedo.a, blendMode == 8 ? 0.0 : 1.0, fade);
	}

	vec3 light = frame.colorIntensity.rgb * illumination;
	vec3 color = displayBlend ? mix(albedo.rgb * displayColor(light), displayColor(target), fade) :
		targetColor(mix(albedo.rgb * light, target, fade));
	fragmentColor = vec4(color, albedo.a);
}
