layout(push_constant) uniform Material {
	uint shader;
	uint blendMode;
	uint flags;
	uint textureCount;
	uint indexedTextures;
	uint layer;
	uint skin;
	uint wrap;
} material;
