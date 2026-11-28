#include "Asset/Format/ADT/adt.hpp"

#include "Asset/bytes.hpp"
#include "Asset/Chunk/id.hpp"
#include "Asset/Chunk/reader.hpp"

#include <algorithm>
#include <bit>
#include <bitset>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace Northrend {

void Adt::parse_version18(const std::span<const std::byte> bytes) {
	static constexpr ChunkId HeaderId {'R', 'D', 'H', 'M'};
	static constexpr ChunkId IndexId {'N', 'I', 'C', 'M'};
	static constexpr ChunkId TexturesId {'X', 'E', 'T', 'M'};
	static constexpr ChunkId M2NamesId {'X', 'D', 'M', 'M'};
	static constexpr ChunkId M2OffsetsId {'D', 'I', 'M', 'M'};
	static constexpr ChunkId WmoNamesId {'O', 'M', 'W', 'M'};
	static constexpr ChunkId WmoOffsetsId {'D', 'I', 'W', 'M'};
	static constexpr ChunkId M2PlacementsId {'F', 'D', 'D', 'M'};
	static constexpr ChunkId WmoPlacementsId {'F', 'D', 'O', 'M'};
	static constexpr ChunkId TerrainId {'K', 'N', 'C', 'M'};
	static constexpr ChunkId HeightsId {'T', 'V', 'C', 'M'};
	static constexpr ChunkId NormalsId {'R', 'N', 'C', 'M'};
	static constexpr ChunkId LayersId {'Y', 'L', 'C', 'M'};
	static constexpr ChunkId AlphaId {'L', 'A', 'C', 'M'};
	static constexpr std::size_t ChunkHeaderSize = 8;
	static constexpr std::size_t HeaderSize = 64;
	static constexpr std::size_t IndexEntrySize = 16;
	static constexpr std::size_t TerrainHeaderSize = 128;
	static constexpr std::size_t HeightDataSize = HeightsPerChunk * sizeof(float);
	static constexpr std::size_t NormalDataSize = HeightsPerChunk * 3;
	static constexpr std::size_t M2PlacementSize = 36;
	static constexpr std::size_t WmoPlacementSize = 64;

	std::array<std::uint32_t, ChunkCount> indexedOffsets {};
	std::array<std::uint32_t, ChunkCount> indexedSizes {};
	std::span<const std::byte> m2Names;
	std::span<const std::byte> m2Offsets;
	std::span<const std::byte> m2PlacementData;
	std::span<const std::byte> wmoNames;
	std::span<const std::byte> wmoOffsets;
	std::span<const std::byte> wmoPlacementData;
	std::bitset<ChunkCount> terrainChunks;
	ChunkReader reader(bytes);
	std::size_t indexChunkOffset = 0;
	std::size_t actualIndexChunkOffset = 0;
	std::size_t textureChunkOffset = 0;
	std::size_t actualTextureChunkOffset = 0;
	std::array<std::size_t, 6> objectChunkOffsets {};
	std::array<std::size_t, 6> actualObjectChunkOffsets {};
	std::array<bool, 6> objectChunksFound {};
	bool headerFound = false;
	bool indexFound = false;
	bool texturesFound = false;

	while (const std::optional<Chunk> chunk = reader.next()) {
		const std::size_t chunkOffset = reader.position() - chunk->size() - ChunkHeaderSize;

		if (chunk->id() == HeaderId) {
			if (headerFound || chunk->size() != HeaderSize) {
				throw std::runtime_error("ADT header chunk is invalid");
			}

			const std::size_t referencedIndexOffset = chunkOffset + ChunkHeaderSize + read_uint32(chunk->bytes(), 4);
			const std::size_t referencedTextureOffset = chunkOffset + ChunkHeaderSize + read_uint32(chunk->bytes(), 8);

			if (referencedIndexOffset > bytes.size() - ChunkHeaderSize ||
				referencedTextureOffset > bytes.size() - ChunkHeaderSize) {
				throw std::runtime_error("ADT header references an invalid chunk");
			}

			indexChunkOffset = referencedIndexOffset;
			textureChunkOffset = referencedTextureOffset;

			for (std::size_t object = 0; object < objectChunkOffsets.size(); ++object) {
				const std::uint32_t relative = read_uint32(chunk->bytes(), 12 + object * sizeof(std::uint32_t));

				if (relative != 0) {
					objectChunkOffsets[object] = chunkOffset + ChunkHeaderSize + relative;
				}
			}

			headerFound = true;
			continue;
		}

		if (chunk->id() == IndexId) {
			if (indexFound || chunk->size() != ChunkCount * IndexEntrySize) {
				throw std::runtime_error("ADT index chunk is invalid");
			}

			if (headerFound && indexChunkOffset != chunkOffset) {
				throw std::runtime_error("ADT header does not reference the index chunk");
			}

			actualIndexChunkOffset = chunkOffset;

			for (std::size_t cell = 0; cell < ChunkCount; ++cell) {
				const std::size_t entryOffset = cell * IndexEntrySize;
				indexedOffsets[cell] = read_uint32(chunk->bytes(), entryOffset);
				indexedSizes[cell] = read_uint32(chunk->bytes(), entryOffset + sizeof(std::uint32_t));
			}

			indexFound = true;
			continue;
		}

		if (chunk->id() == TexturesId) {
			if (texturesFound) {
				throw std::runtime_error("ADT contains duplicate texture names");
			}

			if (headerFound && textureChunkOffset != chunkOffset) {
				throw std::runtime_error("ADT header does not reference the texture chunk");
			}

			const std::span<const std::byte> textureBytes = chunk->bytes();
			std::size_t offset = 0;

			while (offset < textureBytes.size()) {
				std::size_t end = offset;

				while (end < textureBytes.size() && textureBytes[end] != std::byte {0}) {
					++end;
				}

				if (end == textureBytes.size()) {
					throw std::runtime_error("ADT texture name is not terminated");
				}

				if (end == offset) {
					throw std::runtime_error("ADT contains an empty texture name");
				}

				this->textureNames.emplace_back(reinterpret_cast<const char*>(textureBytes.data() + offset),
					end - offset);
				offset = end + 1;
			}

			actualTextureChunkOffset = chunkOffset;
			texturesFound = true;
			continue;
		}

		const auto objectChunk = [&](const std::size_t index, std::span<const std::byte>& destination) {
			if (objectChunksFound[index]) {
				throw std::runtime_error("ADT contains a duplicate map object chunk");
			}

			if (headerFound && objectChunkOffsets[index] != 0 && objectChunkOffsets[index] != chunkOffset) {
				throw std::runtime_error("ADT header does not reference the expected map object chunk");
			}

			destination = chunk->bytes();
			actualObjectChunkOffsets[index] = chunkOffset;
			objectChunksFound[index] = true;
		};

		if (chunk->id() == M2NamesId) {
			objectChunk(0, m2Names);
			continue;
		}

		if (chunk->id() == M2OffsetsId) {
			objectChunk(1, m2Offsets);
			continue;
		}

		if (chunk->id() == WmoNamesId) {
			objectChunk(2, wmoNames);
			continue;
		}

		if (chunk->id() == WmoOffsetsId) {
			objectChunk(3, wmoOffsets);
			continue;
		}

		if (chunk->id() == M2PlacementsId) {
			objectChunk(4, m2PlacementData);
			continue;
		}

		if (chunk->id() == WmoPlacementsId) {
			objectChunk(5, wmoPlacementData);
			continue;
		}

		if (chunk->id() != TerrainId) {
			continue;
		}

		if (chunk->size() < TerrainHeaderSize) {
			throw std::runtime_error("ADT terrain chunk header is truncated");
		}

		const std::size_t x = read_uint32(chunk->bytes(), 4);
		const std::size_t y = read_uint32(chunk->bytes(), 8);
		const std::size_t cell = index(x, y);

		if (terrainChunks.test(cell)) {
			throw std::runtime_error("ADT contains a duplicate terrain chunk");
		}

		const std::uint32_t heightOffset = read_uint32(chunk->bytes(), 20);
		const std::uint32_t normalOffset = read_uint32(chunk->bytes(), 24);
		const std::size_t layers = read_uint32(chunk->bytes(), 12);
		const std::uint32_t layerOffset = read_uint32(chunk->bytes(), 28);
		const std::uint32_t alphaOffset = read_uint32(chunk->bytes(), 36);
		const std::uint32_t alphaSize = read_uint32(chunk->bytes(), 40);

		if (layers > MaximumLayers) {
			throw std::runtime_error("ADT terrain chunk contains too many texture layers");
		}

		if (heightOffset < ChunkHeaderSize || normalOffset < ChunkHeaderSize ||
			(layers != 0 && layerOffset < ChunkHeaderSize)) {
			throw std::runtime_error("ADT terrain chunk contains an invalid data offset");
		}

		const std::size_t heightChunkOffset = static_cast<std::size_t>(heightOffset) - ChunkHeaderSize;
		const std::size_t normalChunkOffset = static_cast<std::size_t>(normalOffset) - ChunkHeaderSize;
		const std::size_t layerChunkOffset = layers == 0 ? 0 : static_cast<std::size_t>(layerOffset) - ChunkHeaderSize;

		if (heightChunkOffset > chunk->size() || chunk->size() - heightChunkOffset < ChunkHeaderSize ||
			normalChunkOffset > chunk->size() || chunk->size() - normalChunkOffset < ChunkHeaderSize ||
			(layers != 0 && (layerChunkOffset > chunk->size() || chunk->size() - layerChunkOffset < ChunkHeaderSize))) {
			throw std::runtime_error("ADT terrain data chunk header is truncated");
		}

		const std::span<const std::byte> heights = chunk->bytes().subspan(heightChunkOffset);
		const std::span<const std::byte> normals = chunk->bytes().subspan(normalChunkOffset);

		if (read_uint32(heights, 0) != HeightsId.raw() || read_uint32(heights, 4) != HeightDataSize ||
			heights.size() - ChunkHeaderSize < HeightDataSize) {
			throw std::runtime_error("ADT height chunk is invalid");
		}

		const std::size_t normalChunkSize = read_uint32(normals, 4);

		if (read_uint32(normals, 0) != NormalsId.raw() || normalChunkSize < NormalDataSize ||
			normals.size() - ChunkHeaderSize < normalChunkSize) {
			throw std::runtime_error("ADT normal chunk is invalid");
		}

		if (layers != 0) {
			const std::span<const std::byte> layerChunk = chunk->bytes().subspan(layerChunkOffset);
			const std::size_t layerBytes = layers * LayerSize;

			if (read_uint32(layerChunk, 0) != LayersId.raw() || read_uint32(layerChunk, 4) != layerBytes ||
				layerChunk.size() - ChunkHeaderSize < layerBytes) {
				throw std::runtime_error("ADT texture layer chunk is invalid");
			}

			this->layerData[cell] = layerChunk.subspan(ChunkHeaderSize, layerBytes);
		}

		if (alphaSize != 0) {
			if (alphaOffset < ChunkHeaderSize || alphaSize < ChunkHeaderSize) {
				throw std::runtime_error("ADT terrain chunk contains invalid alpha map metadata");
			}

			const std::size_t alphaChunkOffset = static_cast<std::size_t>(alphaOffset) - ChunkHeaderSize;

			if (alphaChunkOffset > chunk->size() || alphaSize > chunk->size() - alphaChunkOffset) {
				throw std::runtime_error("ADT alpha map chunk is truncated");
			}

			const std::span<const std::byte> alphaChunk = chunk->bytes().subspan(alphaChunkOffset, alphaSize);
			const std::size_t alphaBytes = alphaSize - ChunkHeaderSize;

			if (read_uint32(alphaChunk, 0) != AlphaId.raw()) {
				throw std::runtime_error("ADT alpha map chunk is invalid");
			}

			this->alphaData[cell] = alphaChunk.subspan(ChunkHeaderSize, alphaBytes);
		}

		for (std::size_t layer = 0; layer < layers; ++layer) {
			const std::size_t entry = layer * LayerSize;
			const std::uint32_t flags = read_uint32(this->layerData[cell], entry + 4);
			const std::size_t offset = read_uint32(this->layerData[cell], entry + 8);

			if ((flags & LayerHasAlpha) != 0 && offset >= this->alphaData[cell].size()) {
				throw std::runtime_error("ADT texture layer references invalid alpha map data");
			}
		}

		this->positionsX[cell] = read_float(chunk->bytes(), 104);
		this->positionsY[cell] = read_float(chunk->bytes(), 108);
		this->baseHeights[cell] = read_float(chunk->bytes(), 112);
		this->holeMasks[cell] = read_uint32(chunk->bytes(), 60);
		this->terrainFlags[cell] = read_uint32(chunk->bytes(), 0);
		this->layerCounts[cell] = static_cast<std::uint8_t>(layers);
		this->heightData[cell] = heights.subspan(ChunkHeaderSize, HeightDataSize);
		this->normalData[cell] = normals.subspan(ChunkHeaderSize, NormalDataSize);

		if (!std::isfinite(this->positionsX[cell]) || !std::isfinite(this->positionsY[cell]) ||
			!std::isfinite(this->baseHeights[cell])) {
			throw std::runtime_error("ADT terrain chunk contains an invalid position");
		}

		for (std::size_t vertex = 0; vertex < HeightsPerChunk; ++vertex) {
			if (!std::isfinite(read_float(this->heightData[cell], vertex * sizeof(float)))) {
				throw std::runtime_error("ADT terrain chunk contains an invalid height");
			}
		}

		terrainChunks.set(cell);
	}

	if (!headerFound || !indexFound || !texturesFound) {
		throw std::runtime_error("ADT is missing a required chunk");
	}

	if (indexChunkOffset != actualIndexChunkOffset || textureChunkOffset != actualTextureChunkOffset) {
		throw std::runtime_error("ADT header does not reference the expected chunks");
	}

	for (std::size_t object = 0; object < objectChunkOffsets.size(); ++object) {
		if (objectChunkOffsets[object] != 0 &&
			(!objectChunksFound[object] || objectChunkOffsets[object] != actualObjectChunkOffsets[object])) {
			throw std::runtime_error("ADT header references a missing map object chunk");
		}
	}

	if (m2Offsets.size() % sizeof(std::uint32_t) != 0 || wmoOffsets.size() % sizeof(std::uint32_t) != 0 ||
		m2PlacementData.size() % M2PlacementSize != 0 || wmoPlacementData.size() % WmoPlacementSize != 0) {
		throw std::runtime_error("ADT map object data has an invalid size");
	}

	for (std::size_t name = 0; name < m2Offsets.size() / sizeof(std::uint32_t); ++name) {
		static_cast<void>(read_name(m2Names, m2Offsets, name));
	}

	for (std::size_t name = 0; name < wmoOffsets.size() / sizeof(std::uint32_t); ++name) {
		static_cast<void>(read_name(wmoNames, wmoOffsets, name));
	}

	const auto vector = [](const std::span<const std::byte> source, const std::size_t offset) {
		return Vector3 {
			.x = read_float(source, offset),
			.y = read_float(source, offset + sizeof(float)),
			.z = read_float(source, offset + sizeof(float) * 2)
		};
	};
	const auto finite = [](const Vector3& value) {
		return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
	};

	this->m2Placements.reserve(m2PlacementData.size() / M2PlacementSize);

	for (std::size_t offset = 0; offset < m2PlacementData.size(); offset += M2PlacementSize) {
		const Vector3 position = vector(m2PlacementData, offset + 8);
		const Vector3 rotation = vector(m2PlacementData, offset + 20);

		if (!finite(position) || !finite(rotation)) {
			throw std::runtime_error("ADT M2 placement contains an invalid transform");
		}

		this->m2Placements.push_back(M2Placement {
			.asset = read_name(m2Names, m2Offsets, read_uint32(m2PlacementData, offset)),
			.position = position,
			.rotation = rotation,
			.id = read_uint32(m2PlacementData, offset + 4),
			.scale = read_uint16(m2PlacementData, offset + 32),
			.flags = read_uint16(m2PlacementData, offset + 34)
		});
	}

	this->wmoPlacements.reserve(wmoPlacementData.size() / WmoPlacementSize);

	for (std::size_t offset = 0; offset < wmoPlacementData.size(); offset += WmoPlacementSize) {
		const Vector3 position = vector(wmoPlacementData, offset + 8);
		const Vector3 rotation = vector(wmoPlacementData, offset + 20);
		const Vector3 minimum = vector(wmoPlacementData, offset + 32);
		const Vector3 maximum = vector(wmoPlacementData, offset + 44);

		if (!finite(position) || !finite(rotation) || !finite(minimum) || !finite(maximum)) {
			throw std::runtime_error("ADT WMO placement contains invalid spatial data");
		}

		this->wmoPlacements.push_back(WmoPlacement {
			.asset = read_name(wmoNames, wmoOffsets, read_uint32(wmoPlacementData, offset)),
			.position = position,
			.rotation = rotation,
			.minimum = minimum,
			.maximum = maximum,
			.id = read_uint32(wmoPlacementData, offset + 4),
			.flags = read_uint16(wmoPlacementData, offset + 56),
			.doodadSet = read_uint16(wmoPlacementData, offset + 58),
			.nameSet = read_uint16(wmoPlacementData, offset + 60),
			.scale = 1.0F
		});
	}

	if (terrainChunks.count() != ChunkCount) {
		throw std::runtime_error("ADT does not contain all terrain chunks");
	}

	for (const std::span<const std::byte> layers : this->layerData) {
		for (std::size_t offset = 0; offset < layers.size(); offset += LayerSize) {
			if (read_uint32(layers, offset) >= this->textureNames.size()) {
				throw std::runtime_error("ADT texture layer references an invalid texture");
			}
		}
	}

	for (std::size_t cell = 0; cell < ChunkCount; ++cell) {
		const std::size_t offset = indexedOffsets[cell];
		const std::size_t size = indexedSizes[cell];

		if (offset > bytes.size() || size < ChunkHeaderSize || size > bytes.size() - offset ||
			offset + size > bytes.size() || read_uint32(bytes, offset) != TerrainId.raw() ||
			read_uint32(bytes, offset + 4) + ChunkHeaderSize != size) {
			throw std::runtime_error("ADT index contains an invalid terrain reference");
		}

		const std::span<const std::byte> terrain = bytes.subspan(offset + ChunkHeaderSize, size - ChunkHeaderSize);

		if (read_uint32(terrain, 4) != cell % Size || read_uint32(terrain, 8) != cell / Size) {
			throw std::runtime_error("ADT index references the wrong terrain cell");
		}
	}
}

}
