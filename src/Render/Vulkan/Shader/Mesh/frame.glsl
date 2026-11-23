layout(std140, set = 0, binding = 0) uniform Frame {
    mat4 viewProjection;
    vec4 directionAmbient;
    vec4 colorIntensity;
} frame;
