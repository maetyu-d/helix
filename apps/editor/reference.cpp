#include "reference.hpp"

#include <map>

#include "helix/opcodes.hpp"

namespace helix::editor {
namespace {

QString text(std::string_view s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

struct Call { const char* arguments; const char* example; };
// Argument names for the calls. An entry without an example inserts the name and a bracket.
const std::map<Op, Call>& calls() {
  static const std::map<Op, Call> all = {
      {Op::Play, {"ticks", "beat"}}, {Op::Wait, {"ticks", "beat"}}, {Op::Rest, {"ticks", "beat"}},
      {Op::Fifth, {"steps", "1"}}, {Op::Oct, {"octaves", "1"}}, {Op::Drift, {"on", "0"}},
      {Op::Set, {"parameter,0-65535", nullptr}}, {Op::Send, {"parameter,0-65535", nullptr}}, {Op::Inst, {"instrument", nullptr}},
      {Op::If, {"condition", nullptr}}, {Op::Store, {"register,value", "0,0"}}, {Op::Trace, {"value", "f"}}, {Op::Branch, {"if zero,otherwise", "E,S"}},
      {Op::Fork, {"direction", "S"}}, {Op::Spawn, {"x,y,direction", "x,y,E"}}, {Op::Kill, {"walker", nullptr}},
      {Op::Join, {"walker", nullptr}}, {Op::Merge, {"walker", nullptr}}, {Op::Distance, {"walker", nullptr}},
      {Op::Broadcast, {"value", "0"}}, {Op::Sync, {"barrier", nullptr}}, {Op::Flood, {"x,y,hue,lightness", nullptr}},
      {Op::CopyRect, {"x,y,w,h,X,Y", nullptr}}, {Op::MoveRect, {"x,y,w,h,X,Y", nullptr}}, {Op::XorRect, {"x,y,w,h,X,Y", nullptr}},
      {Op::Rotate, {"x,y,w,h,turns", nullptr}}, {Op::RollX, {"x,y,w,h,cells", nullptr}}, {Op::RollY, {"x,y,w,h,cells", nullptr}},
      {Op::Tile, {"x,y,w,h,X,Y,W,H", nullptr}}, {Op::Interleave, {"x,y,w,h,X,Y,axis", nullptr}}};
  return all;
}

std::vector<ReferenceEntry> build() {
  std::vector<ReferenceEntry> out;
  for (const OpInfo& op : opcodeTable()) {
    ReferenceEntry e;
    e.meaning = text(op.description);
    const QString name = text(op.spelling);
    if (op.id == static_cast<uint16_t>(Op::Expr)) {
      e.usage = QStringLiteral("{expression}");
      e.insert = QStringLiteral("{");
    } else if (op.signature.empty()) {
      e.usage = e.insert = name;
    } else {
      const auto it = calls().find(static_cast<Op>(op.id));
      const char* arguments = it == calls().end() ? "x,y,w,h" : it->second.arguments;
      const char* example = it == calls().end() ? nullptr : it->second.example;
      e.usage = name + QLatin1Char('(') + QLatin1String(arguments) + QLatin1Char(')');
      e.insert = name + QLatin1Char('(') + (example != nullptr ? QLatin1String(example) + QLatin1Char(')') : QString());
    }
    out.push_back(std::move(e));
  }
  static constexpr const char* names[][3] = {
      {"beat", "beat", "Ticks in one beat, so beat/2 is half a beat"}, {"rand(n)", "rand(", "Random whole number from 0 to n-1"},
      {"min(a,b)", "min(", "The smaller value"}, {"max(a,b)", "max(", "The larger value"}, {"abs(a)", "abs(", "The value without its sign"},
      {"seq(i,a,b,...)", "seq(n,", "The i-th value of a list, starting again at the end. seq(n,0,2,4) steps once per note"},
      {"pick(a,b,...)", "pick(", "One value of a list at random"},
      {"euclid(k,n,i)", "euclid(", "1 on the steps of a rhythm of k hits spread evenly over n steps, otherwise 0. i is the step"},
      {"chance(p)", "chance(", "1 about p times in 100, otherwise 0"},
      {"every(n,i)", "every(", "1 when i is a multiple of n, otherwise 0. every(4,n) is true on every fourth note"},
      {"clamp(v,low,high)", "clamp(", "v kept between low and high"},
      {"ramp(i,n,from,to)", "ramp(", "Goes evenly from one value to another over n steps, then starts again. i is the step"},
      {"bounce(i,n)", "bounce(", "Counts 0 up to n-1 and back down. seq(bounce(n,4),0,1,2,3) plays a list forwards then backwards"},
      {"fifths(step,mode)", "fifths(", "Fifths that reach a step of a seven-note scale. Mode 0 is major, 5 is minor. Use with octaves: FIFTH(fifths(i,0)) OCT(octaves(i,0))"},
      {"octaves(step,mode)", "octaves(", "Octaves that go with fifths for the same step and mode"},
      {"wrap(v,low,high)", "wrap(", "v carried round from high back to low. wrap(n,0,4) counts 0 1 2 3 4 0 1"},
      {"fold(v,low,high)", "fold(", "v turned back at low and high. fold(n,0,4) counts 0 1 2 3 4 3 2 1 0"},
      {"bit(v,i)", "bit(", "1 when bit i of v is set, otherwise 0. bit(0x8a25,n%16) reads a 16-step pattern from one number"},
      {"rot(v,by,width)", "rot(", "The low width bits of v turned left by a number of places. rot(0x9,1,4) is 0x3"},
      {"lfsr(v,width)", "lfsr(", "Next value of a shift register. Keep it in a register: STORE(0,lfsr(r0,4)) repeats after 15 steps"},
      {"t", "t", "Current tick"}, {"n", "n", "Notes this walker has started"}, {"s", "s", "Instructions this walker has completed"},
      {"x", "x", "Column"}, {"y", "y", "Row"}, {"W", "W", "Grid width"}, {"H", "H", "Grid height"},
      {"k", "k", "Walker ID"}, {"d", "d", "Heading, 0-7 clockwise from east"}, {"f", "f", "Effective fifth"}, {"o", "o", "Effective octave"},
      {"h", "h", "Hue of the cell, -1 if none"}, {"b", "b", "Lightness of the cell, -1 if none"}, {"v", "v", "Value stored in the cell"},
      {"r0 to r15", "r0", "Registers, written by STORE"},
      {"area", "area", "Cells in the connected region of this colour"}, {"width", "width", "Width of that region"},
      {"height", "height", "Height of that region"}, {"edge", "edge", "Outline length of that region"},
      {"cx", "cx", "Centre column of that region"}, {"cy", "cy", "Centre row of that region"},
      {"visits", "visits", "Times this walker has entered that region"},
      {"cell(X,Y)", "cell(", "Value stored at X,Y"}, {"hue(X,Y)", "hue(", "Hue at X,Y"}, {"light(X,Y)", "light(", "Lightness at X,Y"},
      {"op(X,Y)", "op(", "Instruction number at X,Y"}, {"visits(X,Y)", "visits(", "Times this walker has landed on X,Y"}};
  for (const auto& n : names) out.push_back({QLatin1String(n[0]), QLatin1String(n[1]), QLatin1String(n[2]), false});
  return out;
}

}  // namespace

const std::vector<ReferenceEntry>& reference() {
  static const std::vector<ReferenceEntry> all = build();
  return all;
}

QString explain(const QString& typed) {
  const QString t = typed.trimmed();
  const QString head = t.startsWith(QLatin1Char('{')) ? QStringLiteral("EXPR") : t.section(QLatin1Char('('), 0, 0).trimmed();
  if (t.startsWith(QLatin1Char('{'))) return reference()[static_cast<size_t>(Op::Expr)].usage + QStringLiteral(": ") + reference()[static_cast<size_t>(Op::Expr)].meaning;
  const OpInfo* op = findOpcode(head.toStdString());
  if (op == nullptr) return {};
  const ReferenceEntry& e = reference()[op->id];
  return e.usage + QStringLiteral(": ") + e.meaning;
}

}  // namespace helix::editor
