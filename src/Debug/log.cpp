#include "Debug/log.hpp"

#if defined(__ANDROID__)
#include <android/log.h>
#else
#include <iostream>
#endif

namespace Northrend::Log {

void error(const char* message) noexcept {
#if defined(__ANDROID__)
	__android_log_write(ANDROID_LOG_ERROR, "Northrend", message);
#else
	std::cerr << message << '\n';
#endif
}

void info(const std::string_view message) noexcept {
#if defined(__ANDROID__)
	__android_log_print(ANDROID_LOG_INFO, "Northrend", "%.*s", static_cast<int>(message.size()), message.data());
#else
	std::cout.write(message.data(), static_cast<std::streamsize>(message.size()));
	std::cout.put('\n');
#endif
}

}
