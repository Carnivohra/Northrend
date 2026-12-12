// Unused channels may contain another chunk's masks.
vec3 terrainWeights(vec4 packed, uint channel, uint layerCount) {
	return vec3(packed[channel], layerCount > 2 ? packed[(channel + 1) & 3] : 0.0,
		layerCount > 3 ? packed[(channel + 2) & 3] : 0.0);
}
