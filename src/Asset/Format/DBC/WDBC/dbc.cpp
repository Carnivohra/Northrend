#include "Asset/Format/DBC/dbc.hpp"

#include "Asset/bytes.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace Northrend {

void DbcTable::parse_wdbc(const std::span<const std::byte> bytes) {
	static constexpr std::size_t headerSize = 20;

	if (bytes.size() < headerSize) {
		throw std::runtime_error("DBC header is incomplete");
	}

	this->recordCount = read_uint32(bytes, 4);
	this->fieldCount = read_uint32(bytes, 8);
	this->recordSize = read_uint32(bytes, 12);
	const std::size_t stringSize = read_uint32(bytes, 16);

	if (this->fieldCount == 0 || this->recordSize == 0) {
		throw std::runtime_error("DBC record layout is invalid");
	}

	if (this->recordSize != 0 && this->recordCount > std::numeric_limits<std::size_t>::max() / this->recordSize) {
		throw std::runtime_error("DBC record data exceeds the platform address space");
	}

	const std::size_t recordsSize = this->recordCount * this->recordSize;

	if (recordsSize > bytes.size() - headerSize || stringSize != bytes.size() - headerSize - recordsSize) {
		throw std::runtime_error("DBC data size does not match its header");
	}

	this->records = bytes.subspan(headerSize, recordsSize);
	this->strings = bytes.subspan(headerSize + recordsSize, stringSize);
}

}
