#pragma once

#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace Northrend::Log {

void error(const char* message) noexcept;
void info(std::string_view message) noexcept;

template <typename... Values> void info(Values&&... values) {
	std::ostringstream stream;
	(stream << ... << std::forward<Values>(values));
	const std::string message = stream.str();
	info(std::string_view(message));
}

}
