#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

#include "frame.glsl"
#include "../Texture/weights.glsl"

layout(set = 1, binding = 0) uniform sampler2D textures[64];
layout(set = 1, binding = 1) uniform sampler2DArray alphaMaps;
layout(set = 1, binding = 2) uniform sampler2DArray blendedTextures;

layout(constant_id = 0) const uint terrainShading = 0;

layout(location = 0) in vec3 worldNormal;
layout(location = 1) in vec2 terrainCoordinates;
layout(location = 2) flat in uvec4 terrainTextures;
layout(location = 3) flat in uint terrainMaterial;
layout(location = 4) in vec3 eyeOffset;
layout(location = 0) out vec4 fragmentColor;

void main() {
	if (terrainShading == 2) {
		fragmentColor = vec4(targetColor(frame.horizon.rgb), 1.0);
		return;
	}

	const uint alphaLayer = terrainMaterial & 0xFF;
	const uint layerCount = ((terrainMaterial >> 8) & 0x3) + 1;
	const vec2 tiledCoordinates = terrainCoordinates * 8.0;
	const float distanceToEye = length(eyeOffset);
	const float coarse = terrainShading == 1 ? 1.0 : smoothstep(350.0, 1050.0, distanceToEye);
	const float fog = horizonFade(distanceToEye);
	const vec2 dx = dFdx(terrainCoordinates), dy = dFdy(terrainCoordinates);
	vec3 albedo = vec3(0.0);

	if (coarse < 1.0) {
		albedo = textureGrad(textures[nonuniformEXT(terrainTextures.x)], tiledCoordinates, dx * 8.0, dy * 8.0).rgb;

		if (layerCount > 1) {
			const vec2 alphaCoordinates = clamp(terrainCoordinates, vec2(0.5 / 64.0), vec2(1.0 - 0.5 / 64.0));
			const vec4 packed = textureGrad(alphaMaps, vec3(alphaCoordinates, float(alphaLayer)), dx, dy);
			const vec3 alpha = terrainWeights(packed, (terrainMaterial >> 18) & 3, layerCount);

			if ((terrainMaterial & (1u << 20)) != 0) {
				albedo *= max(1.0 - dot(alpha.rgb, vec3(1.0)), 0.0);
				albedo +=
					textureGrad(textures[nonuniformEXT(terrainTextures.y)], tiledCoordinates, dx * 8.0, dy * 8.0).rgb *
					alpha.r;

				if (layerCount > 2) {
					albedo += textureGrad(textures[nonuniformEXT(terrainTextures.z)], tiledCoordinates, dx * 8.0,
								  dy * 8.0)
								  .rgb *
						alpha.g;
				}

				if (layerCount > 3) {
					albedo += textureGrad(textures[nonuniformEXT(terrainTextures.w)], tiledCoordinates, dx * 8.0,
								  dy * 8.0)
								  .rgb *
						alpha.b;
				}
			} else {
				albedo = mix(albedo,
					textureGrad(textures[nonuniformEXT(terrainTextures.y)], tiledCoordinates, dx * 8.0, dy * 8.0).rgb,
					alpha.r);

				if (layerCount > 2) {
					albedo = mix(albedo,
						textureGrad(textures[nonuniformEXT(terrainTextures.z)], tiledCoordinates, dx * 8.0, dy * 8.0)
							.rgb,
						alpha.g);
				}

				if (layerCount > 3) {
					albedo = mix(albedo,
						textureGrad(textures[nonuniformEXT(terrainTextures.w)], tiledCoordinates, dx * 8.0, dy * 8.0)
							.rgb,
						alpha.b);
				}
			}
		}
	}

	if (coarse > 0.0) {
		const uint chunkLayer = (terrainMaterial >> 10) & 0xFF;
		const float scale = exp2(0.75 * coarse + 0.75 * fog);
		const vec3 baked =
			textureGrad(blendedTextures, vec3(terrainCoordinates, float(chunkLayer)), dx * scale, dy * scale).rgb;
		albedo = mix(albedo, baked, coarse);
	}

	const float diffuse = max(dot(normalize(worldNormal), -frame.directionAmbient.xyz), 0.0);
	const float illumination = frame.directionAmbient.w + diffuse * frame.colorIntensity.w;
	fragmentColor = vec4(mix(albedo * frame.colorIntensity.rgb * illumination, frame.horizon.rgb, fog), 1.0);
	fragmentColor.rgb = targetColor(fragmentColor.rgb);
}
