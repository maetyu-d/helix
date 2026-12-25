#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

// Locale-independent text helpers.
namespace helix {

std::optional<double> parseDecimal(std::string_view text);  // [+-]digits[.digits][e[+-]digits], finite
std::optional<uint64_t> parseUnsigned(std::string_view text, uint64_t maximum);
std::string formatDecimal(double value);                    // shortest form that round-trips
std::optional<size_t> findInvalidUtf8(std::string_view text);
std::string jsonString(std::string_view text);              // quoted and escaped

}  // namespace helix
