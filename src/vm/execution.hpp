#pragma once
#include "helix/arith.hpp"
#include "helix/machine.hpp"

namespace helix {

struct CommittedView final : ColourView {
  explicit CommittedView(const Grid& g) : grid(g) {}
  uint8_t colour(uint32_t i) const override { return grid[i].colour; }
  const Grid& grid;
};


// One walker acting on its view: the committed grid beneath its private overlay. A null buffer
// means the walker is moving during a commit and sees committed cells only.
struct Execution final : ExprEnv, ColourView, CellBudget {
  enum class Flow : uint8_t { Move, Stay, Halt, Skip };

  Execution(Machine& machine, Walker& walker, RoundBuffer* roundBuffer, bool isPassive = false)
      : m(machine), w(walker), buffer(roundBuffer), passive(isPassive), p(machine.program()),
        lowWater(walker.stack.size()) {}

  void step();                 // execute the current cell, then move
  void move();                 // perform w.pendingSteps, parking when obstructed
  void place(bool initialise); // initial placement accounting

  Cell read(uint32_t index) const;
  uint8_t colour(uint32_t index) const override { return read(index).colour; }
  void charge(uint64_t cells) override { if (!passive) m.charge(cells); }
  int32_t name(ExprName n) override;
  int32_t reg(int32_t index) override { return w.registers[static_cast<size_t>(index)]; }
  int32_t call(ExprCall c, int32_t x, int32_t y) override;
  void divideByZero() override { warn(Code::DIV_ZERO, "division by zero yields zero"); }
  int32_t random(int32_t bound) override {
    if (bound < 1) return 0;
    if (!drawn) preview = w.prng;
    drawn = true;
    const uint32_t r = xorshift32(passive ? preview : w.prng);  // the debugger looks ahead without drawing
    return low32(r % static_cast<uint32_t>(bound));
  }

  Machine& m;
  Walker& w;
  RoundBuffer* buffer;
  bool passive;
  const Program& p;
  size_t lowWater;
  TraceRecord* trace = nullptr;
  std::optional<int32_t> debug;
  uint32_t preview = 1;
  bool drawn = false;

 private:
  using Patch = std::map<uint32_t, Cell>;
  [[noreturn]] void fault(Code code, std::string message) const { throw Machine::Fault{code, std::move(message)}; }
  void warn(Code code, std::string message) {
    if (!passive) m.warn(w.id, {w.x, w.y}, code, std::move(message));
  }
  uint32_t here() const { return p.grid.index(w.x, w.y); }

  int32_t pop();
  void push(int32_t v);
  RegionInfo region(uint32_t index);
  void land();
  bool unitMove();
  void checkPitch(int32_t x, int32_t y, int64_t u, int64_t z) const;
  std::optional<uint32_t> readAddress(int32_t x, int32_t y);
  uint32_t writeAddress(int32_t x, int32_t y) const;
  void write(const Patch& patch);
  void writeOne(uint32_t index, const Cell& cell) { write(Patch{{index, cell}}); }

  Flow dispatch(const Cell& cell);
  void branch(int zero, int nonzero) { w.dir = pop() == 0 ? zero : nonzero; }
  void jump();
  void cellAccess(Op op);
  void transform(Op op, const std::array<int32_t, 8>& a);
  Rect rect(int64_t x, int64_t y, int64_t width, int64_t height) const;
  CellBlock readBlock(const Rect& r) const;
  void clear(Patch& patch, const Rect& r) const;
  void paste(Patch& patch, int32_t x, int32_t y, const CellBlock& block) const;
  void flood(int32_t x, int32_t y, int32_t hue, int32_t light);
  void sleep(int32_t duration);
  const InstrumentDecl& instrument() const;
  size_t parameter(int32_t name) const;
  Event voiceEvent(EventOp op, uint64_t voice, int32_t instrumentIndex) const;
  void startVoice(bool hold);
  void fork(int dir);
  void spawn(int32_t x, int32_t y, int dir);
  void lifecycle(bool merge, int32_t id);
  bool ownBirth(uint32_t id) const;
};

}  // namespace helix
