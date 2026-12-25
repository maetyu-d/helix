#include "helix/text.hpp"

#include <cmath>
#include <locale>
#include <sstream>

namespace helix {

std::optional<double> parseDecimal(std::string_view text) {
  size_t i = 0;
  const auto digits = [&] {
    const size_t start = i;
    while (i < text.size() && text[i] >= '0' && text[i] <= '9') ++i;
    return i > start;
  };
  if (text.size() > 64) return std::nullopt;
  if (i < text.size() && (text[i] == '+' || text[i] == '-')) ++i;
  if (!digits()) return std::nullopt;
  if (i < text.size() && text[i] == '.') {
    ++i;
    if (!digits()) return std::nullopt;
  }
  if (i < text.size() && (text[i] == 'e' || text[i] == 'E')) {
    ++i;
    if (i < text.size() && (text[i] == '+' || text[i] == '-')) ++i;
    if (!digits()) return std::nullopt;
  }
  if (i != text.size()) return std::nullopt;
  std::istringstream in{std::string(text)};
  in.imbue(std::locale::classic());
  double v = 0;
  in >> v;
  if (in.fail() || !std::isfinite(v)) return std::nullopt;
  return v;
}

std::optional<uint64_t> parseUnsigned(std::string_view text, uint64_t maximum) {
  if (text.empty()) return std::nullopt;
  uint64_t v = 0;
  for (char c : text) {
    if (c < '0' || c > '9') return std::nullopt;
    const auto d = static_cast<uint64_t>(c - '0');
    if (v > (maximum - d) / 10 || d > maximum) return std::nullopt;
    v = v * 10 + d;
  }
  return v;
}

std::string formatDecimal(double value) {
  if (value == 0) value = 0;  // drop a negative zero sign
  std::string text;
  for (int precision = 1; precision <= 17; ++precision) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(precision);
    out << value;
    text = out.str();
    const auto back = parseDecimal(text);
    if (back && *back == value) break;
  }
  // Prefer plain digits to an exponent for ordinary magnitudes such as 440 or 16384.
  if (text.find('e') != std::string::npos && std::fabs(value) < 1e15 && value == std::floor(value))
    text = std::to_string(static_cast<int64_t>(value));
  if (text.find_first_of(".e") == std::string::npos) text += ".0";
  return text;
}

std::optional<size_t> findInvalidUtf8(std::string_view s) {
  const auto byte = [&](size_t i) { return static_cast<unsigned>(static_cast<unsigned char>(s[i])); };
  for (size_t i = 0; i < s.size();) {
    const unsigned c = byte(i);
    size_t n = 0;
    unsigned minimum = 0, cp = 0;
    if (c < 0x80) { ++i; continue; }
    if (c >= 0xC2 && c <= 0xDF) { n = 1; minimum = 0x80; cp = c & 0x1Fu; }
    else if (c >= 0xE0 && c <= 0xEF) { n = 2; minimum = 0x800; cp = c & 0x0Fu; }
    else if (c >= 0xF0 && c <= 0xF4) { n = 3; minimum = 0x10000; cp = c & 0x07u; }
    else return i;
    if (i + n >= s.size()) return i;
    for (size_t k = 1; k <= n; ++k) {
      if ((byte(i + k) & 0xC0u) != 0x80u) return i;
      cp = (cp << 6) | (byte(i + k) & 0x3Fu);
    }
    if (cp < minimum || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return i;
    i += n + 1;
  }
  return std::nullopt;
}

std::string jsonString(std::string_view text) {
  static const char* hex = "0123456789abcdef";
  std::string out = "\"";
  for (char c : text) {
    const auto u = static_cast<unsigned char>(c);
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if (u < 0x20) { out += "\\u00"; out += hex[u >> 4]; out += hex[u & 15]; }
    else out += c;
  }
  return out + "\"";
}

}  // namespace helix
