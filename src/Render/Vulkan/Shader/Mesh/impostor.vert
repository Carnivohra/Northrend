#version 450
#extension GL_GOOGLE_include_directive : require

#include "frame.glsl"

layout(location = 0) in vec3 center;
layout(location = 2) in vec2 corner;
layout(location = 3) in mat4 transform;

layout(location = 0) out vec2 atlasUV;
layout(location = 1) flat out vec3 localLight;
layout(location = 2) out vec3 eyeOffset;
layout(location = 3) flat out vec3 depthAxis;
layout(location = 4) out vec2 planeDepth;
layout(location = 5) flat out vec2 depthDelta;

void main() {
	const vec3 origin = (transform * vec4(center, 1)).xyz;
	const mat3 basis = mat3(transform);
	const vec3 eye = normalize((frame.eye.xyz - origin) * basis);
	// The atlas is sampled at 30-degree intervals. Reflections cover all quadrants.
	const vec4 cosine = vec4(1.0, 0.866025404, 0.5, 0.0);
	const vec2 xy = abs(eye.xy);
	const int sector = xy.y <= xy.x * 0.267949192 ? 0 : xy.y <= xy.x ? 1 : xy.y <= xy.x * 3.732050808 ? 2 : 3;
	const vec2 horizontal = vec2(cosine[sector], cosine[3 - sector]) *
		mix(vec2(1.0), vec2(-1.0), lessThan(eye.xy, vec2(0.0)));
	const int upperYaw = eye.x < 0.0 ? 6 - sector : sector;
	const int yawIndex = (eye.y < 0.0 ? 12 - upperYaw : upperYaw) % 12;
	const float z = abs(eye.z);
	const int elevation = int(z > 0.258819045) + int(z > 0.707106781) + int(z > 0.965925826);
	const int pitchIndex = 3 + (eye.z < 0.0 ? -elevation : elevation);
	const vec3 dir = vec3(horizontal * cosine[elevation], sign(eye.z) * cosine[3 - elevation]);
	const vec3 right = vec3(-horizontal.y, horizontal.x, 0.0);
	const vec3 world = origin + basis * (right * corner.x + cross(dir, right) * corner.y);
	eyeOffset = world - frame.eye.xyz;
	depthAxis = basis * dir * abs(corner.x);
	localLight = normalize(-frame.directionAmbient.xyz * basis);
	atlasUV = (vec2(yawIndex, pitchIndex) + sign(corner) * 0.5 + 0.5) / vec2(12, 7);
	gl_Position = frame.viewProjection * vec4(world, 1.0);
	planeDepth = gl_Position.zw;
	depthDelta = (frame.viewProjection * vec4(depthAxis, 0.0)).zw;
	// In reverse Z the front of the enclosing box is an upper bound on the depth
	// reconstructed in the fragment shader. XY and W retain the original quad projection.
	const float extent = 1.733 * length(depthAxis);
	const vec2 centerDepth = (frame.viewProjection * vec4(origin, 1.0)).zw;
	const mat4 rows = transpose(frame.viewProjection);
	const float nearestW = centerDepth.y - extent * length(rows[3].xyz);
	const float front = nearestW > 0.0 ? (centerDepth.x + extent * length(rows[2].xyz)) / nearestW : 1.0;
	gl_Position.z = clamp(front, 0.0, 1.0) * gl_Position.w;
}
