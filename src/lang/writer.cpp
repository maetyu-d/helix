#include <algorithm>

#include "helix/program.hpp"
#include "helix/text.hpp"

namespace helix {

std::string_view modeName(Mode m) {
  switch (m) {
    case Mode::Absolute: return "ABSOLUTE";
    case Mode::Relative: return "RELATIVE";
    case Mode::Free: return "FREE";
  }
  return "";
}

std::string_view collisionName(Collision c) {
  constexpr std::string_view names[] = {"PASS", "BOUNCE", "SWAP", "CROSS", "FUSE", "SPLIT", "MUTATE"};
  return names[static_cast<size_t>(c)];
}

std::string spellInstruction(const Cell& cell, const OperandTuple* tuple) {
  if (tuple != nullptr && !tuple->text.empty()) return tuple->text;
  const OpInfo* info = opcodeInfo(cell.opcode);
  return info == nullptr ? "." : std::string(info->spelling);
}

std::string spellCell(const Cell& cell, const OperandTuple* tuple) {
  std::string out;
  if (cell.colour != kGrey || cell.value != 0) {
    out = "[";
    if (cell.colour == kGrey) out += "grey";
    else if (cell.colour == kWhite) out += "white";
    else if (cell.colour == kBlack) out += "black";
    else out += std::to_string(hueOf(cell.colour)) + "." + std::to_string(lightOf(cell.colour));
    if (cell.value != 0) out += "," + std::to_string(cell.value);
    out += "]";
  }
  return out + spellInstruction(cell, tuple);
}

namespace {

std::string quoted(const std::string& s) {
  std::string out = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out + "\"";
}

std::string formatBpm(uint32_t milli) {
  std::string out = std::to_string(milli / 1000);
  uint32_t frac = milli % 1000;
  if (frac == 0) return out;
  std::string digits = std::to_string(1000 + frac).substr(1);
  while (digits.back() == '0') digits.pop_back();
  return out + "." + digits;
}

const OperandTuple* programTuple(const void* context, uint32_t index) {
  const auto& pool = static_cast<const Program*>(context)->pool;
  return index == 0 || index >= pool.size() ? nullptr : &pool[index];
}

}  // namespace

std::string formatProgram(const Program& p) { return formatProgram(p, p.grid, programTuple, &p); }

std::string formatProgram(const Program& p, const Grid& grid, TupleLookup lookup, const void* context) {
  std::string out;
  for (const LayoutLine& line : p.layout) {
    std::string text;
    switch (line.kind) {
      case LineKind::Comment: break;
      case LineKind::Header: text = "helix 0.1"; break;
      case LineKind::Size: text = "size " + std::to_string(p.width) + " " + std::to_string(p.height); break;
      case LineKind::Origin: text = "origin " + std::to_string(p.originX) + " " + std::to_string(p.originY); break;
      case LineKind::Root: text = "root " + formatDecimal(p.root); break;
      case LineKind::Bpm: text = "bpm " + formatBpm(p.milliBpm); break;
      case LineKind::Ppqn: text = "ppqn " + std::to_string(p.ppqn); break;
      case LineKind::Seed: text = "seed " + std::to_string(p.seed); break;
      case LineKind::BoundaryLine: text = p.boundary == Boundary::Wrap ? "boundary wrap" : "boundary wall"; break;
      case LineKind::CollisionLine: text = "collision " + std::string(collisionName(p.collision)); break;
      case LineKind::Walker: {
        const auto& w = p.walkers[line.index];
        text = "walker " + w.name + " " + std::to_string(w.x) + " " + std::to_string(w.y) + " " +
               std::string(directionName(w.dir)) + " " + std::string(modeName(w.mode));
        if (w.instrument >= 0) text += " " + p.instruments[static_cast<size_t>(w.instrument)].alias;
        break;
      }
      case LineKind::Barrier: {
        const auto& b = p.barriers[line.index];
        text = "barrier " + b.name + " " + std::to_string(b.count);
        break;
      }
      case LineKind::Let: {
        const auto& l = p.lets[line.index];
        text = "let " + l.name;
        for (size_t i = 0; i < l.params.size(); ++i) text += (i == 0 ? "(" : ",") + l.params[i];
        text += (l.params.empty() ? " " : ") ") + l.text;
        break;
      }
      case LineKind::Instrument: {
        const auto& i = p.instruments[line.index];
        text = "instrument " + i.alias + " " + quoted(i.path) + " " + quoted(i.definition) +
               (i.persistent ? " persistent {" : i.gated ? " gated {" : " oneshot {");
        break;
      }
      case LineKind::BindFreq: text = "  freq " + p.instruments[line.index].freq; break;
      case LineKind::BindLength: text = "  length " + p.instruments[line.index].length; break;
      case LineKind::BindGate: text = "  gate " + p.instruments[line.index].gate; break;
      case LineKind::BindOut:
        text = "  out " + p.instruments[line.index].out + " " + std::to_string(p.instruments[line.index].outValue);
        break;
      case LineKind::BindParam: {
        const auto& b = p.instruments[line.index].params[line.sub];
        text = "  param " + b.logical + " " + b.control + " " + formatDecimal(b.minimum) + " " +
               formatDecimal(b.maximum) + " " + std::to_string(b.initial);
        break;
      }
      case LineKind::InstrumentEnd:
      case LineKind::GridClose: text = "}"; break;
      case LineKind::GridOpen: text = "grid {"; break;
      case LineKind::Row:
        text = " ";
        for (int32_t x = 0; x < p.width; ++x) {
          const Cell& c = grid.at(x, static_cast<int32_t>(line.index));
          text += " " + spellCell(c, lookup(context, c.operand));
        }
        break;
    }
    if (!line.comment.empty()) {
      if (line.kind == LineKind::Comment && line.sub != 0) text = "  ";
      else if (line.kind != LineKind::Comment) text += " ";
      text += line.comment;
    }
    out += text;
    out += '\n';
  }
  return out;
}

std::string newDocumentSource(int32_t width, int32_t height) {
  std::string out = "helix 0.1\nsize " + std::to_string(width) + " " + std::to_string(height) +
                    "\nwalker A 0 0 E FREE\ngrid {\n";
  for (int32_t y = 0; y < height; ++y) {
    out += " ";
    for (int32_t x = 0; x < width; ++x) out += (x == 0 && y == 0) ? " @" : " .";
    out += '\n';
  }
  return out + "}\n";
}

}  // namespace helix
