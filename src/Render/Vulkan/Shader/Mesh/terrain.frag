#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

layout(constant_id = 0) const uint preblended = 0;

#include "frame.glsl"

layout(set = 1, binding = 0) uniform sampler2D textures[64];
layout(set = 1, binding = 1) uniform sampler2DArray alphaMaps;
layout(set = 1, binding = 2) uniform sampler2DArray blendedTextures;

layout(push_constant) uniform TerrainDetail {
    float textureMipBias;
} detail;

layout(location = 0) in vec3 worldNormal;
layout(location = 1) in vec2 terrainCoordinates;
layout(location = 2) flat in uvec4 terrainTextures;
layout(location = 3) flat in uint terrainMaterial;
layout(location = 0) out vec4 fragmentColor;

void main() {
    const uint alphaLayer = terrainMaterial & 0xFF;
    const uint layerCount = ((terrainMaterial >> 8) & 0x3) + 1;
    const vec2 tiledCoordinates = terrainCoordinates * 8.0;
    vec3 albedo;

    if (preblended != 0) {
        const uint chunkLayer = (terrainMaterial >> 10) & 0xFF;
        albedo = texture(blendedTextures, vec3(terrainCoordinates, float(chunkLayer)), detail.textureMipBias).rgb;
    } else {
        albedo = texture(textures[nonuniformEXT(terrainTextures.x)], tiledCoordinates).rgb;

        if (layerCount > 1) {
            const vec2 alphaCoordinates = clamp(terrainCoordinates, vec2(0.5 / 64.0), vec2(1.0 - 0.5 / 64.0));
            const vec4 alpha = texture(alphaMaps, vec3(alphaCoordinates, float(alphaLayer)));
            if (alpha.a > 0.5) {
                albedo *= max(1.0 - dot(alpha.rgb, vec3(1.0)), 0.0);
                albedo += texture(textures[nonuniformEXT(terrainTextures.y)], tiledCoordinates).rgb * alpha.r;

                if (layerCount > 2) {
                    albedo += texture(textures[nonuniformEXT(terrainTextures.z)], tiledCoordinates).rgb * alpha.g;
                }

                if (layerCount > 3) {
                    albedo += texture(textures[nonuniformEXT(terrainTextures.w)], tiledCoordinates).rgb * alpha.b;
                }
            } else {
                albedo = mix(albedo, texture(textures[nonuniformEXT(terrainTextures.y)], tiledCoordinates).rgb, alpha.r);

                if (layerCount > 2) {
                    albedo =
                        mix(albedo, texture(textures[nonuniformEXT(terrainTextures.z)], tiledCoordinates).rgb, alpha.g);
                }

                if (layerCount > 3) {
                    albedo =
                        mix(albedo, texture(textures[nonuniformEXT(terrainTextures.w)], tiledCoordinates).rgb, alpha.b);
                }
            }
        }
    }

    const float diffuse = max(dot(normalize(worldNormal), -frame.directionAmbient.xyz), 0.0);
    const float illumination = frame.directionAmbient.w + diffuse * frame.colorIntensity.w;
    fragmentColor = vec4(albedo * frame.colorIntensity.rgb * illumination, 1.0);
}
