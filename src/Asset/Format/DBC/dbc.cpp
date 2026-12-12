#include "Asset/Format/DBC/dbc.hpp"

#include "Asset/bytes.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace Northrend {

std::optional<DbcFormat> dbc_format(const std::span<const std::byte> bytes) noexcept {
	if (bytes.size() >= 4 && bytes[0] == std::byte {'W'} && bytes[1] == std::byte {'D'} &&
		bytes[2] == std::byte {'B'} && bytes[3] == std::byte {'C'}) {
		return DbcFormat::wdbc;
	}

	return std::nullopt;
}

DbcTable::DbcTable(std::shared_ptr<const AssetData> data) : data(std::move(data)) {
	if (!this->data) {
		throw std::invalid_argument("DBC data cannot be empty");
	}

	const std::span<const std::byte> bytes = this->data->bytes();

	if (dbc_format(bytes) == DbcFormat::wdbc) {
		this->parse_wdbc(bytes);
		return;
	}

	throw std::runtime_error("Unsupported DBC format");
}

std::size_t DbcTable::record_count() const noexcept {
	return this->recordCount;
}

std::size_t DbcTable::field_count() const noexcept {
	return this->fieldCount;
}

std::size_t DbcTable::record_size() const noexcept {
	return this->recordSize;
}

std::span<const std::byte> DbcTable::record(const std::size_t index) const {
	if (index >= this->recordCount) {
		throw std::out_of_range("DBC record index is out of range");
	}

	return this->records.subspan(index * this->recordSize, this->recordSize);
}

std::uint32_t DbcTable::field(const std::size_t record, const std::size_t column) const {
	if (record >= this->recordCount) {
		throw std::out_of_range("DBC record index is out of range");
	}

	if (column >= this->fieldCount) {
		throw std::out_of_range("DBC field index is out of range");
	}

	if (this->fieldCount > std::numeric_limits<std::size_t>::max() / sizeof(std::uint32_t) ||
		this->fieldCount * sizeof(std::uint32_t) != this->recordSize) {
		throw std::logic_error("DBC fields are not stored as contiguous 32-bit values");
	}

	return read_uint32(this->records, record * this->recordSize + column * sizeof(std::uint32_t));
}

std::string_view DbcTable::string(const std::uint32_t offset) const {
	if (offset >= this->strings.size()) {
		throw std::out_of_range("DBC string offset is out of range");
	}

	const auto begin = this->strings.begin() + offset;
	const auto end = std::find(begin, this->strings.end(), std::byte {0});

	if (end == this->strings.end()) {
		throw std::runtime_error("DBC string is not terminated");
	}

	return std::string_view {
		reinterpret_cast<const char*>(this->strings.data() + offset), static_cast<std::size_t>(end - begin)
	};
}

std::uint32_t DbcTable::read_uint32(const std::span<const std::byte> bytes, const std::size_t offset) {
	return read_little_endian<std::uint32_t>(bytes, offset, "DBC value exceeds the available data");
}

}
