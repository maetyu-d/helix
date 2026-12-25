#include "helix/machine.hpp"
#include "helix/text.hpp"

namespace helix {
namespace {

std::string text(uint64_t v) { return "\"" + std::to_string(v) + "\""; }
std::string point(const Coordinate& c) { return "[" + std::to_string(c.x) + "," + std::to_string(c.y) + "]"; }
template <class T> std::string list(const std::vector<T>& values) {
  std::string out = "[";
  for (size_t i = 0; i < values.size(); ++i) out += (i ? "," : "") + std::to_string(values[i]);
  return out + "]";
}

std::string eventBody(const Event& e, const Program& p) {
  std::string out = "\"op\":" + jsonString(eventOpName(e.op)) + ",\"event\":" + text(e.sequence);
  if (e.walker != 0) out += ",\"walker\":" + std::to_string(e.walker);
  if (e.voice != 0) out += ",\"voice\":" + text(e.voice);
  if (e.instrument >= 0) out += ",\"instrument\":" + jsonString(p.instruments[static_cast<size_t>(e.instrument)].alias);
  if (e.op == EventOp::Start) {
    out += ",\"F\":" + std::to_string(e.fifths) + ",\"O\":" + std::to_string(e.octaves) +
           ",\"root\":" + formatDecimal(e.root) + ",\"held\":" + (e.held ? "true" : "false");
    if (e.suppressed) out += ",\"suppressed\":true";
  }
  if (e.op == EventOp::Debug) out += ",\"value\":" + std::to_string(e.value);
  if (e.op == EventOp::Start || e.op == EventOp::Control) {
    out += ",\"controls\":{";
    for (size_t i = 0; i < e.controls.size(); ++i)
      out += (i ? "," : "") + jsonString(e.controls[i].first) + ":" + std::to_string(e.controls[i].second);
    out += "}";
  }
  return out;
}

std::string diagnosticBody(const Diagnostic& d) {
  std::string out = "\"code\":" + jsonString(codeName(d.code)) + ",\"severity\":" +
                    (d.severity == Severity::Error ? "\"error\"" : "\"warning\"");
  if (d.span) out += ",\"line\":" + std::to_string(d.span->line) + ",\"column\":" + std::to_string(d.span->column);
  if (d.walker) out += ",\"walker\":" + std::to_string(*d.walker);
  if (d.at) out += ",\"at\":" + point(*d.at);
  return out + ",\"message\":" + jsonString(d.message);
}

}  // namespace

std::string eventJson(const Event& e, const Program& p) {
  return "{\"schema\":1,\"kind\":\"event\",\"tick\":" + text(e.tick) + "," + eventBody(e, p) + "}";
}

std::string diagnosticJson(const Diagnostic& d) {
  std::string out = "{\"schema\":1,\"kind\":\"diagnostic\"";
  if (d.tick) out += ",\"tick\":" + text(*d.tick);
  return out + "," + diagnosticBody(d) + "}";
}

std::string traceJson(const TraceRecord& r, const Program& p) {
  constexpr std::string_view kinds[] = {"step", "event", "diagnostic", "collision", "commit", "edit"};
  std::string out = "{\"schema\":1,\"kind\":" + jsonString(kinds[static_cast<size_t>(r.kind)]) + ",\"tick\":" + text(r.tick) +
                    ",\"round\":" + std::to_string(r.round) + ",\"seq\":" + text(r.sequence);
  const auto writes = [&] {
    std::string w = ",\"writes\":[";
    for (size_t i = 0; i < r.writes.size(); ++i)
      w += (i ? "," : "") + std::string("[") + std::to_string(r.writes[i].x) + "," + std::to_string(r.writes[i].y) + "," +
           jsonString(r.writes[i].cell) + "]";
    w += "]";
    if (r.writeCount > r.writes.size()) w += ",\"writeCount\":" + text(r.writeCount);
    return w;
  };
  switch (r.kind) {
    case TraceRecord::Kind::Step:
      out += ",\"walker\":" + std::to_string(r.walker) + ",\"from\":" + point(r.from) + ",\"to\":" + point(r.to) +
             ",\"dir\":" + jsonString(directionName(r.dir)) + ",\"op\":" + jsonString(r.instruction) +
             ",\"F\":" + std::to_string(r.fifths) + ",\"O\":" + std::to_string(r.octaves) +
             ",\"popped\":" + std::to_string(r.popped) + ",\"pushed\":" + list(r.pushed);
      if (r.writeCount != 0) out += writes();
      if (r.debug) out += ",\"debug\":" + std::to_string(*r.debug);
      if (!r.state.empty()) out += ",\"state\":" + jsonString(r.state);
      if (r.wake != 0) out += ",\"wake\":" + text(r.wake);
      break;
    case TraceRecord::Kind::Event: out += "," + eventBody(*r.event, p); break;
    case TraceRecord::Kind::Diagnostic: out += "," + diagnosticBody(*r.diagnostic); break;
    case TraceRecord::Kind::Collision:
      out += ",\"mode\":" + jsonString(r.state) + ",\"at\":" + point(r.from) + ",\"walkers\":" + list(r.born);
      break;
    case TraceRecord::Kind::Commit:
      out += ",\"written\":" + text(r.writeCount) + ",\"born\":" + list(r.born) + ",\"ended\":" + list(r.ended) +
             ",\"resumed\":" + list(r.resumed);
      break;
    case TraceRecord::Kind::Edit: out += writes(); break;
  }
  return out + "}";
}

}  // namespace helix
