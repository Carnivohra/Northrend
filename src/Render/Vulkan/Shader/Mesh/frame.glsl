layout(std140, set = 0, binding = 0) uniform Frame {
	mat4 viewProjection;
	vec4 directionAmbient;
	vec4 colorIntensity;
	vec4 eye;
	vec4 horizon;
	vec4 right;
	vec4 up;
} frame;

float horizonFade(float distanceToEye) {
	return smoothstep(0.0, 1.0, distanceToEye * frame.eye.w - 0.25);
}

vec3 displayColor(vec3 linear) {
	return mix(12.92 * linear, 1.055 * pow(max(linear, vec3(0)), vec3(1.0 / 2.4)) - 0.055,
		greaterThan(linear, vec3(0.0031308)));
}

vec3 targetColor(vec3 linear) {
	return frame.horizon.w > 0.5 ? displayColor(linear) : linear;
}
