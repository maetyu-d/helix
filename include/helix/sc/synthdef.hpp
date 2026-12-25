#pragma once
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "helix/program.hpp"

namespace helix::sc {

struct SynthDefInfo { std::string name; std::vector<std::string> controls; };
// Reads names from a version 2 SynthDef file. Sets error when the bytes are not acceptable.
std::optional<std::vector<SynthDefInfo>> parseSynthDefs(std::span<const uint8_t> data, std::string& error);
// Confirms that every instrument's file is readable and offers the mapped controls.
std::vector<Diagnostic> checkAssets(const Program& program, const std::filesystem::path& documentDirectory);
std::filesystem::path assetPath(const InstrumentDecl& i, const std::filesystem::path& documentDirectory);

}  // namespace helix::sc
