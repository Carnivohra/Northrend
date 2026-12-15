#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"

layout(set = 1, binding = 0) uniform sampler2D textures[64];

layout(location = 0) in vec2 atlasUV;
layout(location = 1) flat in vec3 localLight;
layout(location = 2) in vec3 eyeOffset;
layout(location = 3) flat in vec3 depthAxis;
layout(location = 4) in vec2 planeDepth;
layout(location = 5) flat in vec2 depthDelta;
layout(depth_less) out float gl_FragDepth;
layout(location = 0) out vec4 fragmentColor;

void main() {
	const vec4 sampleColor = textureLod(textures[0], atlasUV, 0);

	if (sampleColor.a < 0.25) {
		discard;
	}

	const vec4 surface = textureLod(textures[1], atlasUV, 0) / sampleColor.a;
	const float offset = 2.0 * clamp(surface.a, 0.0, 1.0) - 1.0;
	const vec3 toSurface = eyeOffset + depthAxis * offset;
	const vec2 clip = planeDepth + depthDelta * offset;
	gl_FragDepth = clamp(clip.x / clip.y, 0.0, gl_FragCoord.z);
	const vec2 oct = surface.xy * 2.0 - 1.0;
	vec3 normal = vec3(oct, 1.0 - abs(oct.x) - abs(oct.y));
	normal.xy += mix(vec2(1.0), vec2(-1.0), greaterThanEqual(normal.xy, vec2(0.0))) * max(-normal.z, 0.0);
	const float light = mix(frame.directionAmbient.w +
			max(dot(normalize(normal), localLight), 0.0) * frame.colorIntensity.w,
		1.0, clamp(surface.b, 0.0, 1.0));
	fragmentColor = vec4(mix(sampleColor.rgb / sampleColor.a * frame.colorIntensity.rgb * light, frame.horizon.rgb,
							 horizonFade(length(toSurface))),
		1.0);
	fragmentColor.rgb = targetColor(fragmentColor.rgb);
}
