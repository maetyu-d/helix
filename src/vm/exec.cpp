#include <algorithm>
#include <tuple>

#include "execution.hpp"

namespace helix {

// ---- Stack and views ---------------------------------------------------------------------

int32_t Execution::pop() {
  if (w.stack.empty()) {
    warn(Code::UNDERFLOW_STACK, "pop from an empty stack yields zero");
    return 0;
  }
  const int32_t v = w.stack.back();
  w.stack.pop_back();
  lowWater = std::min(lowWater, w.stack.size());
  return v;
}

void Execution::push(int32_t v) {
  if (w.stack.size() >= kMaxStack) fault(Code::STACK_OVERFLOW, "stack exceeds 1024 words");
  w.stack.push_back(v);
}

Cell Execution::read(uint32_t index) const {
  if (buffer != nullptr && !buffer->overlay.empty()) {
    const auto it = buffer->overlay.find(index);
    if (it != buffer->overlay.end()) return it->second;
  }
  return m.s_.grid[index];
}

RegionInfo Execution::region(uint32_t index) {
  if (passive) {
    RegionCache scratch(p.width, p.height);
    return scratch.query(index, *this, nullptr);
  }
  if (buffer != nullptr && buffer->colourDirty) return buffer->regions.query(index, *this, this);
  return m.s_.regions.query(index, CommittedView(m.s_.grid), this);
}

int32_t Execution::name(ExprName n) {
  switch (n) {
    case ExprName::Tick: return low32(m.s_.tick);
    case ExprName::EventCount: return low32(w.eventCount);
    case ExprName::Executed: return low32(w.executed);
    case ExprName::X: return w.x;
    case ExprName::Y: return w.y;
    case ExprName::Width: return p.width;
    case ExprName::Height: return p.height;
    case ExprName::Walker: return low32(w.id);
    case ExprName::Direction: return w.dir;
    case ExprName::Fifth: return low32s(m.pitch(w).first);
    case ExprName::Octave: return low32s(m.pitch(w).second);
    case ExprName::Hue: return hueOf(read(here()).colour);
    case ExprName::Light: return lightOf(read(here()).colour);
    case ExprName::Value: return read(here()).value;
    case ExprName::Beat: return low32(p.ppqn);
    default: break;
  }
  const RegionInfo r = region(here());
  switch (n) {
    case ExprName::Area: return low32(r.area);
    case ExprName::RegionWidth: return r.width();
    case ExprName::RegionHeight: return r.height();
    case ExprName::Edge: return low32(r.edge);
    case ExprName::CentroidX: return r.centroidX();
    case ExprName::CentroidY: return r.centroidY();
    default: {
      const auto it = w.regionVisits.find(r.key());
      return it == w.regionVisits.end() ? 0 : low32(it->second);
    }
  }
}

int32_t Execution::call(ExprCall c, int32_t x, int32_t y) {
  const auto index = readAddress(x, y);
  if (!index) return 0;
  switch (c) {
    case ExprCall::Cell: return read(*index).value;
    case ExprCall::Hue: return hueOf(read(*index).colour);
    case ExprCall::Light: return lightOf(read(*index).colour);
    case ExprCall::Opcode: return read(*index).opcode;
    case ExprCall::Visits: {
      const auto it = w.visits.find(*index);
      return it == w.visits.end() ? 0 : low32(it->second);
    }
  }
  return 0;
}

std::optional<uint32_t> Execution::readAddress(int32_t x, int32_t y) {
  if (p.boundary == Boundary::Wrap)
    return p.grid.index(static_cast<int32_t>(floorMod(x, p.width)), static_cast<int32_t>(floorMod(y, p.height)));
  if (p.grid.contains(x, y)) return p.grid.index(x, y);
  warn(Code::BOUNDS, "read outside the grid yields zero");
  return std::nullopt;
}

uint32_t Execution::writeAddress(int32_t x, int32_t y) const {
  if (p.boundary == Boundary::Wrap)
    return p.grid.index(static_cast<int32_t>(floorMod(x, p.width)), static_cast<int32_t>(floorMod(y, p.height)));
  if (!p.grid.contains(x, y)) fault(Code::BAD_WRITE, "write outside the grid");
  return p.grid.index(x, y);
}

void Execution::write(const Patch& patch) {
  std::vector<ColourChange> changes;
  for (const auto& [index, cell] : patch) {
    if (!cellAllowed(cell)) fault(Code::BAD_WRITE, "white and black cells allow only a dot with value zero");
    const uint8_t old = read(index).colour;
    if (old != cell.colour) changes.push_back({index, old, cell.colour});
  }
  if (!changes.empty()) {
    if (!buffer->colourDirty) {
      buffer->colourDirty = true;
      buffer->regions = RegionCache(p.width, p.height);
      buffer->committedVisits = w.regionVisits;
    }
    for (uint64_t key : buffer->regions.invalidate(changes, *this, m.s_.trackRegions, this)) {
      if (w.regionVisits.erase(key) != 0 && buffer->committedVisits.contains(key)) buffer->displaced.insert(key);
    }
  }
  for (const auto& [index, cell] : patch) buffer->overlay[index] = cell;
  if (trace != nullptr) {
    trace->writeCount += patch.size();
    for (const auto& [index, cell] : patch) {
      if (trace->writes.size() >= 64) break;
      const auto width = static_cast<uint32_t>(p.width);
      trace->writes.push_back({static_cast<int32_t>(index % width), static_cast<int32_t>(index / width), m.spell(cell)});
    }
  }
}

// ---- Movement ----------------------------------------------------------------------------

void Execution::checkPitch(int32_t x, int32_t y, int64_t u, int64_t z) const {
  const bool absolute = w.mode == Mode::Absolute;
  const int64_t f = absolute ? int64_t{x} - p.originX + u : u;
  const int64_t o = absolute ? int64_t{p.originY} - y + z : z;
  if (f > kPitchLimit || f < -kPitchLimit || o > kPitchLimit || o < -kPitchLimit)
    fault(Code::PITCH_RANGE, "pitch coordinate exceeds 10000000");
}

void Execution::land() {
  const uint32_t index = here();
  ++w.visits[index];
  if (m.s_.trackRegions) ++w.regionVisits[region(index).key()];
  const uint8_t c = read(index).colour;
  if (c == kGrey) { w.previousColour = -1; return; }
  if (!isChromatic(c)) return;  // white keeps the remembered colour
  const int32_t previous = w.previousColour;
  if (previous >= 0 && previous != c) {
    int64_t dh = floorMod(hueOf(c) - previous / 3, 12);
    if (dh > 6) dh -= 12;
    const int64_t db = floorMod(lightOf(c) - previous % 3, 3);
    if (db == 1) {
      push(static_cast<int32_t>(dh));
    } else {
      const int64_t multiplier = db == 0 ? 1 : pop();
      const int64_t u = w.u + w.orientation * dh * multiplier;
      checkPitch(w.x, w.y, u, w.z);
      w.u = u;
    }
  }
  w.previousColour = c;
}

void Execution::place(bool initialise) {
  const uint32_t index = here();
  ++w.visits[index];
  if (m.s_.trackRegions) ++w.regionVisits[region(index).key()];
  const uint8_t c = read(index).colour;
  if (initialise) w.previousColour = isChromatic(c) ? c : -1;
}

bool Execution::unitMove() {
  for (int k = 0; k < 8; ++k) {
    const int d = (w.dir + k) & 7;
    int32_t x = w.x + kDx[d], y = w.y + kDy[d];
    if (p.boundary == Boundary::Wrap) {
      x = static_cast<int32_t>(floorMod(x, p.width));
      y = static_cast<int32_t>(floorMod(y, p.height));
    } else if (!p.grid.contains(x, y)) {
      continue;
    }
    if (read(p.grid.index(x, y)).colour == kBlack) continue;
    int64_t u = w.u, z = w.z;
    if (w.mode == Mode::Relative) {
      u += int64_t{w.orientation} * (w.drift ? kDx[d] : x - w.x);
      z += w.drift ? -kDy[d] : w.y - y;
    }
    checkPitch(x, y, u, z);
    w.dir = d;
    w.x = x;
    w.y = y;
    w.u = u;
    w.z = z;
    land();
    return true;
  }
  return false;
}

void Execution::move() {
  while (w.pendingSteps > 0) {
    if (!unitMove()) {
      w.block = Block::Move;
      return;
    }
    --w.pendingSteps;
  }
}

void Execution::jump() {
  const int32_t y = pop();
  const int32_t x = pop();
  if (p.boundary == Boundary::Wall && !p.grid.contains(x, y)) fault(Code::BAD_JUMP, "jump outside the grid");
  const uint32_t index = writeAddress(x, y);
  if (read(index).colour == kBlack) fault(Code::BAD_JUMP, "jump to a black cell");
  const auto tx = static_cast<int32_t>(index % static_cast<uint32_t>(p.width));
  const auto ty = static_cast<int32_t>(index / static_cast<uint32_t>(p.width));
  checkPitch(tx, ty, w.u, w.z);
  w.x = tx;
  w.y = ty;
}

// ---- Dispatch ----------------------------------------------------------------------------

void Execution::step() {
  const Cell cell = read(here());
  const Flow flow = dispatch(cell);
  ++w.executed;
  if (flow == Flow::Halt) return;
  if (flow == Flow::Stay) { land(); return; }
  w.pendingSteps = flow == Flow::Skip ? 2 : 1;
  if (w.block == Block::None) move();
}

void Execution::sleep(int32_t duration) {
  if (duration < 1) fault(Code::BAD_DURATION, "duration must be from 1 to 2147483647 ticks");
  if (m.s_.tick > UINT64_MAX - static_cast<uint32_t>(duration)) fault(Code::BAD_DURATION, "time overflow");
  w.wake = m.s_.tick + static_cast<uint32_t>(duration);
}

Execution::Flow Execution::dispatch(const Cell& cell) {
  const auto op = static_cast<Op>(cell.opcode);
  if (op >= Op::East && op <= Op::NorthEast) { w.dir = static_cast<int32_t>(cell.opcode) - 1; return Flow::Move; }
  if (op >= Op::Digit0 && op <= Op::Digit9) {
    push(static_cast<int32_t>(cell.opcode) - static_cast<int32_t>(Op::Digit0));
    return Flow::Move;
  }
  // Every operand is evaluated left to right against the view before this instruction.
  std::array<int32_t, 8> a{};
  const OperandTuple* tuple = m.tuple(cell.operand);
  const size_t arity = tuple == nullptr ? 0 : tuple->args.size();
  for (size_t i = 0; i < arity; ++i) {
    const Operand& arg = tuple->args[i];
    a[i] = arg.kind == Operand::Kind::Expr ? evalExpr(arg.expr, *this) : arg.index;
  }
  const auto binary = [&](auto f) {
    const int32_t r = pop();
    const int32_t l = pop();
    bool zero = false;
    const int32_t v = f(l, r, zero);
    if (zero) divideByZero();
    push(v);
  };
  switch (op) {
    case Op::Dot: break;
    case Op::Stop:
      m.endWalker(w, Status::Ended, buffer->events, false);
      return Flow::Halt;
    case Op::Slash: w.dir = directionOf(-kDy[w.dir], -kDx[w.dir]); break;
    case Op::Backslash: w.dir = directionOf(kDy[w.dir], kDx[w.dir]); break;
    case Op::TurnRight: w.dir = (w.dir + 2) & 7; break;
    case Op::TurnLeft: w.dir = (w.dir + 6) & 7; break;
    case Op::TurnBack: w.dir = (w.dir + 4) & 7; break;
    case Op::RandomDirection: w.dir = static_cast<int32_t>(xorshift32(w.prng) & 7u); break;
    case Op::Skip: return Flow::Skip;
    case Op::If: return a[0] == 0 ? Flow::Skip : Flow::Move;
    case Op::BranchHorizontal: branch(0, 4); break;
    case Op::BranchVertical: branch(2, 6); break;
    case Op::Branch: branch(a[0], a[1]); break;
    case Op::Jump: jump(); return Flow::Stay;
    case Op::Expr: push(a[0]); break;
    case Op::Duplicate: {
      const int32_t v = pop();
      push(v);
      push(v);
      break;
    }
    case Op::Drop: pop(); break;
    case Op::Swap: {
      const int32_t top = pop(), under = pop();
      push(top);
      push(under);
      break;
    }
    case Op::Add: binary([](int32_t l, int32_t r, bool&) { return wrapAdd(l, r); }); break;
    case Op::Subtract: binary([](int32_t l, int32_t r, bool&) { return wrapSub(l, r); }); break;
    case Op::Multiply: binary([](int32_t l, int32_t r, bool&) { return wrapMul(l, r); }); break;
    case Op::Divide: binary([](int32_t l, int32_t r, bool& z) { return divide(l, r, z); }); break;
    case Op::Remainder: binary([](int32_t l, int32_t r, bool& z) { return remainder(l, r, z); }); break;
    case Op::BitAnd: binary([](int32_t l, int32_t r, bool&) { return low32(word(l) & word(r)); }); break;
    case Op::BitOr: binary([](int32_t l, int32_t r, bool&) { return low32(word(l) | word(r)); }); break;
    case Op::BitXor: binary([](int32_t l, int32_t r, bool&) { return low32(word(l) ^ word(r)); }); break;
    case Op::Equal: binary([](int32_t l, int32_t r, bool&) { return int32_t{l == r}; }); break;
    case Op::Greater: binary([](int32_t l, int32_t r, bool&) { return int32_t{l > r}; }); break;
    case Op::BitNot: push(low32(~word(pop()))); break;
    case Op::LogicalNot: push(pop() == 0); break;
    case Op::Store:
      if (a[0] < 0 || a[0] > 15) fault(Code::BAD_REGISTER, "register index must be 0-15");
      w.registers[static_cast<size_t>(a[0])] = a[1];
      break;
    case Op::Trace: {
      Event e;
      e.op = EventOp::Debug;
      e.walker = w.id;
      e.value = a[0];
      debug = a[0];
      m.emit(buffer->events, std::move(e));
      break;
    }
    case Op::GetValue: case Op::PutValue: case Op::SetHue: case Op::SetLight: case Op::InstallOp:
    case Op::EraseCell: case Op::CopyCell: case Op::MoveCell: case Op::SwapCells:
      cellAccess(op);
      break;

    case Op::Fifth: {
      const int64_t u = w.u + int64_t{w.orientation} * a[0];
      checkPitch(w.x, w.y, u, w.z);
      w.u = u;
      break;
    }
    case Op::Oct:
      checkPitch(w.x, w.y, w.u, w.z + a[0]);
      w.z += a[0];
      break;
    case Op::Inv: w.orientation = -w.orientation; break;
    case Op::Root: m.setPitch(w, 0, 0); break;
    case Op::Anchor: {
      const auto [f, o] = m.pitch(w);
      w.anchor = {f, o, w.orientation};
      break;
    }
    case Op::Return:
      m.setPitch(w, w.anchor.fifths, w.anchor.octaves);
      w.orientation = w.anchor.orientation;
      break;
    case Op::Comma: push(static_cast<int32_t>(m.pitch(w).first / 12)); break;
    case Op::Temper: w.u -= m.pitch(w).first / 12 * 12; break;
    case Op::Drift: w.drift = a[0] != 0; break;
    case Op::Distance: {
      const auto locate = [&](uint32_t id) -> const RoundStart* {
        for (const auto& r : m.s_.roundStart)
          if (r.id == id) return &r;
        return nullptr;
      };
      const RoundStart* other = locate(word(a[0]));
      const RoundStart* self = locate(w.id);
      if (other == nullptr || self == nullptr) {
        warn(Code::NO_TARGET, "DISTANCE target is not alive");
        push(0);
        push(0);
      } else {
        push(low32s(other->fifths - self->fifths));
        push(low32s(other->octaves - self->octaves));
      }
      break;
    }

    case Op::Inst: w.instrument = a[0]; break;
    case Op::Set: {
      instrument();
      const size_t slot = parameter(a[0]);
      w.banks[static_cast<size_t>(w.instrument)][slot] = static_cast<uint16_t>(std::clamp(a[1], 0, 65535));
      break;
    }
    case Op::Send: {
      const InstrumentDecl& i = instrument();
      const size_t slot = parameter(a[0]);
      for (const HeldVoice& h : w.held) {
        if (h.instrument != w.instrument) continue;
        Event e = voiceEvent(EventOp::Control, h.voice, h.instrument);
        e.controls.emplace_back(i.params[slot].logical, static_cast<uint16_t>(std::clamp(a[1], 0, 65535)));
        m.emit(buffer->events, std::move(e));
      }
      break;
    }
    case Op::Play: {
      const int32_t duration = arity == 0 ? static_cast<int32_t>(p.ppqn) : a[0];
      instrument();
      sleep(duration);
      startVoice(false);
      break;
    }
    case Op::Hold: startVoice(true); break;
    case Op::Release:
      for (const HeldVoice& h : w.held) m.emit(buffer->events, voiceEvent(EventOp::Release, h.voice, h.instrument));
      w.held.clear();
      break;
    case Op::Wait: case Op::Rest: sleep(a[0]); break;

    case Op::Fork: fork(a[0]); break;
    case Op::Spawn: spawn(a[0], a[1], a[2]); break;
    case Op::Kill: lifecycle(false, a[0]); break;
    case Op::Merge: lifecycle(true, a[0]); break;
    case Op::Join: {
      const uint32_t id = word(a[0]);
      if (id == w.id) fault(Code::SELF_JOIN, "a walker cannot join itself");
      if (!ownBirth(id) && !m.knownWalker(id)) fault(Code::UNKNOWN_WALKER, "JOIN target does not exist");
      const auto& live = m.s_.roundStart;
      if (ownBirth(id) || std::any_of(live.begin(), live.end(), [&](const RoundStart& r) { return r.id == id; })) {
        w.block = Block::Join;
        w.blockArgument = id;
      }
      break;
    }
    case Op::Broadcast: buffer->messages.push_back(a[0]); break;
    case Op::Recv:
      if (w.inbox.empty()) {
        w.block = Block::Receive;
      } else {
        const int32_t v = w.inbox.front();
        push(v);
        w.inbox.erase(w.inbox.begin());
      }
      break;
    case Op::Sync:
      w.block = Block::Sync;
      w.blockArgument = static_cast<uint32_t>(a[0]);
      break;
    default: transform(op, a); break;
  }
  return Flow::Move;
}

void Execution::cellAccess(Op op) {
  if (op == Op::CopyCell || op == Op::MoveCell || op == Op::SwapCells) {
    const int32_t dy = pop(), dx = pop(), sy = pop(), sx = pop();
    if (op == Op::CopyCell) {
      const auto source = readAddress(sx, sy);
      const uint32_t target = writeAddress(dx, dy);
      if (!source) writeOne(target, Cell{});
      else if (*source != target) writeOne(target, read(*source));
      return;
    }
    const uint32_t source = writeAddress(sx, sy), target = writeAddress(dx, dy);
    if (source == target) return;
    write(Patch{{source, op == Op::MoveCell ? Cell{} : read(target)}, {target, read(source)}});
    return;
  }
  const bool ternary = op != Op::GetValue && op != Op::EraseCell;
  const int32_t q = ternary ? pop() : 0;
  const int32_t y = pop(), x = pop();
  if (op == Op::GetValue) {
    const auto index = readAddress(x, y);
    push(index ? read(*index).value : 0);
    return;
  }
  const uint32_t index = writeAddress(x, y);
  Cell cell = read(index);
  switch (op) {
    case Op::EraseCell: cell = Cell{}; break;
    case Op::PutValue: cell.value = q; break;
    case Op::SetHue: case Op::SetLight: {
      if (cell.colour == kWhite || cell.colour == kBlack) fault(Code::BAD_WRITE, "white and black cells have no hue or lightness");
      const int hue = std::max(0, hueOf(cell.colour)), light = std::max(0, lightOf(cell.colour));
      cell.colour = op == Op::SetHue ? chromatic(static_cast<int>(floorMod(q, 12)), light)
                                     : chromatic(hue, static_cast<int>(floorMod(q, 3)));
      break;
    }
    default: {
      const OpInfo* info = q < 0 ? nullptr : opcodeInfo(static_cast<uint32_t>(q));
      if (info == nullptr || info->requiresOperands()) fault(Code::BAD_OPCODE, "opcode is unknown or needs operands");
      cell.opcode = info->id;
      cell.operand = 0;
      break;
    }
  }
  writeOne(index, cell);
}

// ---- Rectangles --------------------------------------------------------------------------

Rect Execution::rect(int64_t x, int64_t y, int64_t width, int64_t height) const {
  if (width < 1 || height < 1 || x < 0 || y < 0 || x + width > p.width || y + height > p.height)
    fault(Code::BAD_RECT, "rectangle must have positive size and lie inside the grid");
  return {static_cast<int32_t>(x), static_cast<int32_t>(y), static_cast<int32_t>(width), static_cast<int32_t>(height)};
}

CellBlock Execution::readBlock(const Rect& r) const {
  CellBlock b{r.w, r.h, {}};
  b.cells.reserve(static_cast<size_t>(r.w) * static_cast<size_t>(r.h));
  for (int32_t j = 0; j < r.h; ++j)
    for (int32_t i = 0; i < r.w; ++i) b.cells.push_back(read(p.grid.index(r.x + i, r.y + j)));
  return b;
}

void Execution::clear(Patch& patch, const Rect& r) const {
  for (int32_t j = 0; j < r.h; ++j)
    for (int32_t i = 0; i < r.w; ++i) patch[p.grid.index(r.x + i, r.y + j)] = Cell{};
}

void Execution::paste(Patch& patch, int32_t x, int32_t y, const CellBlock& b) const {
  for (int32_t j = 0; j < b.h; ++j)
    for (int32_t i = 0; i < b.w; ++i) patch[p.grid.index(x + i, y + j)] = b.at(i, j);
}

void Execution::transform(Op op, const std::array<int32_t, 8>& a) {
  if (op == Op::Flood) { flood(a[0], a[1], a[2], a[3]); return; }
  const Rect r = rect(a[0], a[1], a[2], a[3]);
  const uint64_t area = static_cast<uint64_t>(r.w) * static_cast<uint64_t>(r.h);
  Patch patch;
  switch (op) {
    case Op::CopyRect: case Op::MoveRect: {
      rect(a[4], a[5], r.w, r.h);
      charge(area * (op == Op::MoveRect ? 3 : 2));
      const CellBlock b = readBlock(r);
      if (op == Op::MoveRect) clear(patch, r);
      paste(patch, a[4], a[5], b);
      break;
    }
    case Op::Rotate: {
      const auto turns = static_cast<int>(floorMod(a[4], 4));
      if (turns % 2 != 0) rect(r.x, r.y, r.h, r.w);
      charge(area * 3);
      CellBlock b = readBlock(r);
      for (int i = 0; i < turns; ++i) b = transformBlock(b, Symmetry::Quarter);
      clear(patch, r);
      paste(patch, r.x, r.y, b);
      break;
    }
    case Op::Transpose:
      rect(r.x, r.y, r.h, r.w);
      charge(area * 3);
      clear(patch, r);
      paste(patch, r.x, r.y, transformBlock(readBlock(r), Symmetry::Transpose));
      break;
    case Op::Interleave: {
      if (a[6] != 0 && a[6] != 1) fault(Code::BAD_ARGUMENT, "INTERLEAVE axis must be 0 or 1");
      const Rect second = rect(a[4], a[5], r.w, r.h);
      const bool rows = a[6] == 1;
      rect(r.x, r.y, rows ? r.w : int64_t{r.w} * 2, rows ? int64_t{r.h} * 2 : r.h);
      charge(area * 4);
      paste(patch, r.x, r.y, interleaveBlocks(readBlock(r), readBlock(second), rows));
      break;
    }
    case Op::Tile: {
      const Rect target = rect(a[4], a[5], a[6], a[7]);
      charge(area + static_cast<uint64_t>(target.w) * static_cast<uint64_t>(target.h));
      const CellBlock b = readBlock(r);
      for (int32_t j = 0; j < target.h; ++j)
        for (int32_t i = 0; i < target.w; ++i)
          patch[p.grid.index(target.x + i, target.y + j)] = b.at(i % r.w, j % r.h);
      break;
    }
    case Op::XorRect: {
      const Rect target = rect(a[4], a[5], r.w, r.h);
      charge(area * 3);
      const CellBlock source = readBlock(r);
      CellBlock b = readBlock(target);
      for (size_t i = 0; i < b.cells.size(); ++i) b.cells[i].value ^= source.cells[i].value;
      paste(patch, target.x, target.y, b);
      break;
    }
    default: {
      charge(area * 2);
      CellBlock b = readBlock(r);
      switch (op) {
        case Op::MirrorX: b = transformBlock(b, Symmetry::MirrorX); break;
        case Op::MirrorY: b = transformBlock(b, Symmetry::MirrorY); break;
        case Op::RollX: b = rollBlock(b, a[4], 0); break;
        case Op::RollY: b = rollBlock(b, 0, a[4]); break;
        case Op::Invert: b = invertBlock(b); break;
        case Op::Erode: b = erodeBlock(b); break;
        case Op::Dilate: b = dilateBlock(b); break;
        case Op::Shuffle:
          for (size_t i = b.cells.size(); i-- > 1;) std::swap(b.cells[i], b.cells[xorshift32(w.prng) % (i + 1)]);
          break;
        default: fault(Code::BAD_OPCODE, "opcode has no implementation");
      }
      paste(patch, r.x, r.y, b);
      break;
    }
  }
  write(patch);
}

void Execution::flood(int32_t x, int32_t y, int32_t hue, int32_t light) {
  const uint32_t seed = writeAddress(x, y);
  const uint8_t target = chromatic(static_cast<int>(floorMod(hue, 12)), static_cast<int>(floorMod(light, 3)));
  const RegionInfo r = region(seed);
  if (r.colour == target) return;
  charge(r.area);
  Patch patch;
  std::vector<uint32_t> pending;
  const auto visit = [&](uint32_t index) {
    if (patch.contains(index)) return;
    Cell c = read(index);
    if (c.colour != r.colour) return;
    c.colour = target;
    patch.emplace(index, c);
    pending.push_back(index);
  };
  visit(seed);
  while (!pending.empty()) {
    const uint32_t index = pending.back();
    pending.pop_back();
    const auto cx = static_cast<int32_t>(index % static_cast<uint32_t>(p.width));
    const auto cy = static_cast<int32_t>(index / static_cast<uint32_t>(p.width));
    for (int d = 0; d < 8; d += 2)
      if (p.grid.contains(cx + kDx[d], cy + kDy[d])) visit(p.grid.index(cx + kDx[d], cy + kDy[d]));
  }
  write(patch);
}

// ---- Voices ------------------------------------------------------------------------------

const InstrumentDecl& Execution::instrument() const {
  if (w.instrument < 0) fault(Code::NO_INSTRUMENT, "no instrument is selected");
  return p.instruments[static_cast<size_t>(w.instrument)];
}

size_t Execution::parameter(int32_t name) const {
  const InstrumentDecl& i = instrument();
  const int slot = i.findParam(name);
  if (slot < 0) fault(Code::BAD_PARAMETER, "instrument '" + i.alias + "' has no parameter '" + p.paramNames[static_cast<size_t>(name)] + "'");
  return static_cast<size_t>(slot);
}

Event Execution::voiceEvent(EventOp op, uint64_t voice, int32_t instrumentIndex) const {
  Event e;
  e.op = op;
  e.walker = w.id;
  e.voice = voice;
  e.instrument = instrumentIndex;
  return e;
}

void Execution::startVoice(bool hold) {
  const InstrumentDecl& i = instrument();
  if (hold && !i.gated) fault(Code::BAD_PARAMETER, "HOLD needs a gated instrument");
  Event e = voiceEvent(EventOp::Start, m.s_.nextVoice, w.instrument);
  std::tie(e.fifths, e.octaves) = m.pitch(w);
  e.root = p.root;
  e.held = hold;
  if (!hold && i.gated && w.wake > m.s_.tick) e.length = w.wake - m.s_.tick;
  const auto& bank = w.banks[static_cast<size_t>(w.instrument)];
  for (size_t k = 0; k < i.params.size(); ++k) e.controls.emplace_back(i.params[k].logical, bank[k]);
  std::sort(e.controls.begin(), e.controls.end());
  if (!i.freq.empty() && !frequency(p.root, e.fifths, e.octaves)) {  // an unpitched instrument always sounds
    e.suppressed = true;
    warn(Code::FREQUENCY_RANGE, "frequency outside 1-20000 Hz, server start suppressed");
  }
  m.emit(buffer->events, std::move(e));
  const uint64_t voice = m.s_.nextVoice++;
  if (hold) w.held.push_back({voice, w.instrument});
  else if (i.gated) buffer->releases.push_back({w.wake, {voice, w.instrument}});
  else w.ownsOneShots = true;
  ++w.eventCount;
}

// ---- Lifecycle requests ------------------------------------------------------------------

bool Execution::ownBirth(uint32_t id) const {
  return std::any_of(buffer->births.begin(), buffer->births.end(), [&](const Birth& b) { return b.walker.id == id; });
}

void Execution::fork(int dir) {
  // Checked first so that a faulting FORK never consumes an ID.
  if (w.stack.size() >= kMaxStack) fault(Code::STACK_OVERFLOW, "stack exceeds 1024 words");
  Birth b;
  b.walker = w;
  Walker& c = b.walker;
  c.id = m.reserveWalker();
  b.issuer = c.parent = w.id;
  c.prng = seedFor(p.seed, c.id);
  c.dir = dir;
  c.visits.clear();
  c.regionVisits.clear();
  c.inbox.clear();
  c.held.clear();
  c.ownsOneShots = false;
  c.tickInstructions = 0;
  ++c.executed;  // the clone resumes after the completed FORK
  c.pendingSteps = 1;
  const auto id = low32(c.id);
  c.stack.push_back(0);
  buffer->births.push_back(std::move(b));
  push(id);
}

void Execution::spawn(int32_t x, int32_t y, int dir) {
  const uint32_t index = writeAddress(x, y);
  if (read(index).colour == kBlack) fault(Code::BAD_BIRTH, "SPAWN target is black");
  Birth b;
  m.initialiseWalker(b.walker, m.reserveWalker());
  b.issuer = b.walker.parent = w.id;
  b.spawned = true;
  b.walker.x = static_cast<int32_t>(index % static_cast<uint32_t>(p.width));
  b.walker.y = static_cast<int32_t>(index / static_cast<uint32_t>(p.width));
  b.walker.dir = dir;
  b.walker.mode = w.mode;
  b.walker.instrument = w.instrument;
  b.walker.wake = m.s_.tick;
  const auto id = low32(b.walker.id);
  buffer->births.push_back(std::move(b));
  push(id);
}

void Execution::lifecycle(bool merge, int32_t value) {
  const uint32_t id = word(value);
  if (merge && id == w.id) fault(Code::BAD_ARGUMENT, "a walker cannot merge with itself");
  if (!ownBirth(id) && !m.knownWalker(id)) fault(Code::UNKNOWN_WALKER, "target walker does not exist");
  buffer->lifecycle.push_back({merge, id});
}

}  // namespace helix
