layout(std140, set = 0, binding = 0) uniform Frame {
	mat4 viewProjection;
	vec4 directionAmbient;
	vec4 colorIntensity;
	vec4 eye;
	vec4 horizon;
}
frame;

float horizonFade(float distanceToEye) {
	return smoothstep(800.0, 4200.0, distanceToEye);
}
