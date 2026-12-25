#include "helix/sc/synthdef.hpp"

#include <algorithm>
#include <fstream>
#include <map>

namespace helix::sc {
namespace {

struct Malformed { const char* what; };

struct Input {
  std::span<const uint8_t> in;
  size_t at = 0;
  size_t left() const { return in.size() - at; }
  uint64_t raw(size_t n) {
    if (left() < n) throw Malformed{"file is truncated"};
    uint64_t v = 0;
    for (size_t i = 0; i < n; ++i) v = (v << 8) | in[at++];
    return v;
  }
  void skip(uint64_t n) {
    if (left() < n) throw Malformed{"file is truncated"};
    at += static_cast<size_t>(n);
  }
  // Counts are signed on disk. Each element needs at least `unit` bytes, which bounds the count.
  uint64_t count(size_t bytes, size_t unit) {
    const uint64_t n = raw(bytes);
    if (n > left() / std::max<size_t>(unit, 1)) throw Malformed{"a length exceeds the file"};
    return n;
  }
  std::string text() {
    const auto n = static_cast<size_t>(raw(1));
    if (left() < n) throw Malformed{"a name exceeds the file"};
    std::string s(in.begin() + static_cast<std::ptrdiff_t>(at), in.begin() + static_cast<std::ptrdiff_t>(at + n));
    at += n;
    return s;
  }
};

}  // namespace

std::optional<std::vector<SynthDefInfo>> parseSynthDefs(std::span<const uint8_t> data, std::string& error) {
  try {
    Input f{data};
    if (f.raw(4) != 0x53436766) throw Malformed{"not a compiled SynthDef file (missing SCgf header)"};
    if (f.raw(4) != 2) throw Malformed{"unsupported SynthDef file version, write it with SuperCollider 3.5 or later"};
    std::vector<SynthDefInfo> out;
    const uint64_t definitions = f.count(2, 1);
    for (uint64_t d = 0; d < definitions; ++d) {
      SynthDefInfo info;
      info.name = f.text();
      f.skip(f.count(4, 4) * 4);  // constants
      const uint64_t parameters = f.count(4, 4);
      f.skip(parameters * 4);
      const uint64_t names = f.count(4, 5);
      for (uint64_t i = 0; i < names; ++i) {
        info.controls.push_back(f.text());
        if (f.raw(4) >= parameters) throw Malformed{"a control index is out of range"};
      }
      const uint64_t ugens = f.count(4, 12);
      for (uint64_t u = 0; u < ugens; ++u) {
        f.text();
        f.skip(1);
        const uint64_t inputs = f.raw(4), outputs = f.raw(4);
        f.skip(2);
        if (inputs > f.left() / 8) throw Malformed{"a length exceeds the file"};
        f.skip(inputs * 8);
        f.skip(outputs);
      }
      const uint64_t variants = f.count(2, 1);
      for (uint64_t v = 0; v < variants; ++v) {
        f.text();
        f.skip(parameters * 4);
      }
      out.push_back(std::move(info));
    }
    if (f.left() != 0) throw Malformed{"unexpected data after the last definition"};
    return out;
  } catch (const Malformed& m) {
    error = m.what;
    return std::nullopt;
  }
}

std::filesystem::path assetPath(const InstrumentDecl& i, const std::filesystem::path& documentDirectory) {
  return (documentDirectory / std::filesystem::path(std::u8string(i.path.begin(), i.path.end()))).lexically_normal();
}

std::vector<Diagnostic> checkAssets(const Program& program, const std::filesystem::path& documentDirectory) {
  std::vector<Diagnostic> out;
  std::map<std::string, std::filesystem::path> owners;
  for (const InstrumentDecl& i : program.instruments) {
    const auto fail = [&](const std::string& message) {
      out.push_back(Diagnostic{Code::ASSET, Severity::Error, "instrument '" + i.alias + "': " + message});
    };
    const auto path = assetPath(i, documentDirectory);
    const auto shown = path.string();
    std::error_code ec;
    const auto size = std::filesystem::is_regular_file(path, ec) ? std::filesystem::file_size(path, ec) : 0;
    std::ifstream file(path, std::ios::binary);
    if (ec || !file || size == 0) { fail("cannot read " + shown); continue; }
    if (size > 16u * 1024u * 1024u) { fail(shown + " exceeds 16 MiB"); continue; }
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file) { fail("cannot read " + shown); continue; }
    if (shown.find_first_of("*?[") != std::string::npos) { fail("the server expands *, ? and [ in paths, rename " + shown); continue; }
    std::string error;
    const auto defs = parseSynthDefs(bytes, error);
    if (!defs) { fail(shown + ": " + error); continue; }
    const auto def = std::find_if(defs->begin(), defs->end(), [&](const SynthDefInfo& d) { return d.name == i.definition; });
    if (def == defs->end()) {
      std::string names;
      for (const auto& d : *defs) names += (names.empty() ? "" : ", ") + d.name;
      fail(shown + " does not define \"" + i.definition + "\", it defines " + (names.empty() ? "nothing" : names));
      continue;
    }
    const auto [owner, fresh] = owners.emplace(i.definition, path);
    if (!fresh && owner->second != path) fail("definition \"" + i.definition + "\" is also loaded from " + owner->second.string());
    std::vector<std::string> controls;
    if (!i.freq.empty()) controls.push_back(i.freq);
    if (!i.gate.empty()) controls.push_back(i.gate);
    if (!i.out.empty()) controls.push_back(i.out);
    if (!i.length.empty()) controls.push_back(i.length);
    for (const auto& p : i.params) controls.push_back(p.control);
    for (const auto& c : controls)
      if (std::find(def->controls.begin(), def->controls.end(), c) == def->controls.end())
        fail("definition \"" + i.definition + "\" has no control '" + c + "'");
  }
  return out;
}

}  // namespace helix::sc
