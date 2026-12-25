#include "helix/expr.hpp"

#include <algorithm>
#include <array>
#include <memory>
#include <utility>

#include "helix/arith.hpp"

namespace helix {
namespace {

struct NameEntry { std::string_view text; ExprName name; };
constexpr NameEntry kNames[] = {
    {"t", ExprName::Tick}, {"n", ExprName::EventCount}, {"s", ExprName::Executed},
    {"x", ExprName::X}, {"y", ExprName::Y}, {"W", ExprName::Width}, {"H", ExprName::Height},
    {"k", ExprName::Walker}, {"d", ExprName::Direction}, {"f", ExprName::Fifth},
    {"o", ExprName::Octave}, {"h", ExprName::Hue}, {"b", ExprName::Light}, {"v", ExprName::Value},
    {"a", ExprName::Area}, {"area", ExprName::Area}, {"width", ExprName::RegionWidth},
    {"height", ExprName::RegionHeight}, {"edge", ExprName::Edge}, {"cx", ExprName::CentroidX},
    {"cy", ExprName::CentroidY}, {"visits", ExprName::RegionVisits}, {"beat", ExprName::Beat}};
struct CallEntry { std::string_view text; ExprCall call; };
constexpr CallEntry kCalls[] = {{"cell", ExprCall::Cell}, {"hue", ExprCall::Hue},
                                {"light", ExprCall::Light}, {"op", ExprCall::Opcode},
                                {"visits", ExprCall::Visits}};
struct FunctionEntry { std::string_view text; ExprOpCode op; int arity; };
constexpr FunctionEntry kFunctions[] = {{"min", ExprOpCode::Min, 2}, {"max", ExprOpCode::Max, 2},
                                        {"abs", ExprOpCode::Abs, 1}, {"rand", ExprOpCode::Random, 1},
                                        {"seq", ExprOpCode::Sequence, 0}, {"pick", ExprOpCode::Pick, 0},
                                        {"euclid", ExprOpCode::Euclid, 3}, {"chance", ExprOpCode::Chance, 1},
                                        {"every", ExprOpCode::Every, 2}, {"clamp", ExprOpCode::Clamp, 3},
                                        {"ramp", ExprOpCode::Ramp, 4}, {"bounce", ExprOpCode::Bounce, 2},
                                        {"fifths", ExprOpCode::ScaleFifths, 2}, {"octaves", ExprOpCode::ScaleOctaves, 2},
                                        {"wrap", ExprOpCode::Wrap, 3}, {"fold", ExprOpCode::Fold, 3},
                                        {"bit", ExprOpCode::Bit, 2}, {"rot", ExprOpCode::Rotate, 3},
                                        {"lfsr", ExprOpCode::Lfsr, 2}};  // 0 takes a list

// r0 to r15, or -1.
int registerIndex(std::string_view word) {
  if (word.size() < 2 || word.size() > 3 || word[0] != 'r' || (word.size() == 3 && word[1] == '0')) return -1;
  int index = 0;
  for (char c : word.substr(1)) {
    if (c < '0' || c > '9') return -1;
    index = index * 10 + (c - '0');
  }
  return index < 16 ? index : -1;
}

enum class Tok : uint8_t { End, Number, Ident, Punct };
struct Token { Tok kind = Tok::End; std::string_view text; size_t at = 0; uint32_t value = 0; };

struct Binary { std::string_view text; int prec; ExprOpCode op; };
constexpr int kTernary = 1, kOrOr = 2, kAndAnd = 3, kUnary = 12, kPrimary = 13;
constexpr Binary kBinary[] = {
    {"|", 4, ExprOpCode::Or}, {"^", 5, ExprOpCode::Xor}, {"&", 6, ExprOpCode::And},
    {"==", 7, ExprOpCode::Eq}, {"!=", 7, ExprOpCode::Ne}, {"<", 8, ExprOpCode::Lt},
    {"<=", 8, ExprOpCode::Le}, {">", 8, ExprOpCode::Gt}, {">=", 8, ExprOpCode::Ge},
    {"<<", 9, ExprOpCode::Shl}, {">>", 9, ExprOpCode::Shr}, {"+", 10, ExprOpCode::Add},
    {"-", 10, ExprOpCode::Sub}, {"*", 11, ExprOpCode::Mul}, {"/", 11, ExprOpCode::Div},
    {"%", 11, ExprOpCode::Rem}};

// The parser emits bytecode fragments directly. Jump targets inside a fragment are relative to
// its own start and are rebased on append, so no recursive tree walk is needed later.
struct Fragment { std::vector<ExprOp> ops; std::string text; int prec = kPrimary; };

bool isIdentStart(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool isDigit(char c) { return c >= '0' && c <= '9'; }

class Parser {
 public:
  Parser(std::string_view text, const std::vector<LetDecl>* lets, const std::vector<std::string>* params = nullptr)
      : text_(text), lets_(lets), params_(params) { next(); }

  ExprCompile run() {
    ExprCompile out;
    try {
      Fragment f = expression(kTernary);
      if (tok_.kind != Tok::End) fail(Code::SYNTAX, "unexpected '" + std::string(tok_.text) + "' in expression");
      ExprResult r;
      r.code.ops = std::move(f.ops);
      r.code.usesRegionVisits = usesRegionVisits_;
      r.text = std::move(f.text);
      r.expanded = expanded_.empty() ? r.text : expand();
      if (!verifyExpr(r.code)) fail(Code::EXPR_INVALID, "expression failed bytecode verification");
      out.result = std::move(r);
    } catch (const ExprError& e) {
      out.error = e;
    }
    return out;
  }

 private:
  // The let bodies go in brackets, and a second pass drops the brackets that are not needed.
  std::string expand() {
    expanded_ += text_.substr(copied_);
    ExprCompile full = Parser(expanded_, nullptr, params_).run();
    if (!full.result) failAt(Code::EXPR_LIMIT, "expression nesting exceeds 64 once its names are written out", 0, text_.size());
    return full.result->text;
  }

  [[noreturn]] void failAt(Code code, std::string message, size_t at, size_t length) {
    throw ExprError{code, std::move(message), at, length == 0 ? 1 : length};
  }
  [[noreturn]] void fail(Code code, std::string message) {
    failAt(code, std::move(message), tok_.at, tok_.text.size());
  }

  void next() {
    while (pos_ < text_.size() && (text_[pos_] == ' ' || text_[pos_] == '\t')) ++pos_;
    tok_ = Token{};
    tok_.at = pos_;
    if (pos_ >= text_.size()) return;
    const char c = text_[pos_];
    if (isDigit(c)) { number(); return; }
    if (isIdentStart(c)) {
      size_t e = pos_;
      while (e < text_.size() && (isIdentStart(text_[e]) || isDigit(text_[e]))) ++e;
      take(Tok::Ident, e - pos_);
      return;
    }
    for (std::string_view two : {"&&", "||", "==", "!=", "<=", ">=", "<<", ">>"})
      if (text_.substr(pos_, 2) == two) { take(Tok::Punct, 2); return; }
    if (std::string_view("+-*/%&|^!~<>?:(),").find(c) == std::string_view::npos)
      lexError_ = "unexpected character in expression";
    take(Tok::Punct, 1);
  }
  void take(Tok kind, size_t n) { tok_.kind = kind; tok_.text = text_.substr(pos_, n); pos_ += n; }

  void number() {
    size_t e = pos_;
    uint64_t v = 0;
    bool tooBig = false;
    if (text_[e] == '0' && e + 1 < text_.size() && (text_[e + 1] == 'x' || text_[e + 1] == 'X')) {
      e += 2;
      const size_t first = e;
      for (; e < text_.size(); ++e) {
        const char c = text_[e];
        uint64_t digit = 0;
        if (isDigit(c)) digit = static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f') digit = static_cast<uint64_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') digit = static_cast<uint64_t>(c - 'A' + 10);
        else break;
        v = v * 16 + digit;
        if (v > 0xffffffffu) { tooBig = true; v = 0xffffffffu; }
      }
      if (e == first) lexError_ = "hexadecimal literal needs digits";
    } else {
      for (; e < text_.size() && isDigit(text_[e]); ++e) {
        v = v * 10 + static_cast<uint64_t>(text_[e] - '0');
        if (v > 0xffffffffu) { tooBig = true; v = 0xffffffffu; }
      }
    }
    if (tooBig) lexError_ = "literal exceeds 0xffffffff";
    if (e < text_.size() && isIdentStart(text_[e])) lexError_ = "malformed number";
    take(Tok::Number, e - pos_);
    tok_.value = static_cast<uint32_t>(v);
  }

  bool is(std::string_view p) const { return tok_.kind == Tok::Punct && tok_.text == p; }
  void expect(std::string_view p) {
    check();
    if (!is(p)) fail(Code::SYNTAX, "expected '" + std::string(p) + "' in expression");
    next();
  }
  void check() {
    if (!lexError_.empty()) fail(Code::SYNTAX, lexError_);
  }

  void append(std::vector<ExprOp>& to, const std::vector<ExprOp>& from) {
    if (to.size() + from.size() > kMaxExprOps) limit();
    const auto base = static_cast<int32_t>(to.size());
    for (ExprOp op : from) {
      if (op.op == ExprOpCode::Jump || op.op == ExprOpCode::JumpIfZero) op.arg += base;
      to.push_back(op);
    }
  }
  void emit(std::vector<ExprOp>& to, ExprOpCode op, int32_t arg = 0) {
    if (to.size() >= kMaxExprOps) limit();
    to.push_back({op, arg});
  }
  [[noreturn]] void limit() {
    failAt(Code::EXPR_LIMIT, "expression exceeds 256 compiled operations", 0, text_.size());
  }

  struct Depth {
    explicit Depth(Parser& p) : parser(p) {
      if (++parser.depth_ > kMaxExprDepth) parser.fail(Code::EXPR_LIMIT, "expression nesting exceeds 64");
    }
    ~Depth() { --parser.depth_; }
    Depth(const Depth&) = delete;
    Depth& operator=(const Depth&) = delete;
    Parser& parser;
  };

  static std::string wrap(const Fragment& f, int minimum) {
    return f.prec < minimum ? "(" + f.text + ")" : f.text;
  }

  Fragment primary() {
    check();
    Fragment f;
    const Token t = tok_;
    if (t.kind == Tok::Number) {
      next();
      emit(f.ops, ExprOpCode::Push, low32(t.value));
      f.text = std::string(t.text);
      for (char& c : f.text)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
      return f;
    }
    if (t.kind == Tok::Ident) {
      next();
      f.text = std::string(t.text);
      if (is("(")) return call(t);
      if (const int index = registerIndex(t.text); index >= 0) { emit(f.ops, ExprOpCode::Register, index); return f; }
      for (const auto& entry : kNames)
        if (entry.text == t.text) {
          if (entry.name == ExprName::RegionVisits) usesRegionVisits_ = true;
          emit(f.ops, ExprOpCode::Name, static_cast<int32_t>(entry.name));
          return f;
        }
      if (params_ != nullptr && std::find(params_->begin(), params_->end(), t.text) != params_->end()) {
        emit(f.ops, ExprOpCode::Push, 0);  // stands in while the body is checked
        return f;
      }
      if (lets_ != nullptr)
        for (const auto& let : *lets_)
          if (let.name == t.text) {
            if (!let.params.empty()) failAt(Code::ARITY, takes(let), t.at, t.text.size());
            usesRegionVisits_ = usesRegionVisits_ || let.code.usesRegionVisits;
            append(f.ops, let.code.ops);
            expanded_ += text_.substr(copied_, t.at - copied_);
            expanded_ += "(" + let.expanded + ")";
            copied_ = t.at + t.text.size();
            return f;
          }
      failAt(Code::UNKNOWN_NAME, "unknown name '" + std::string(t.text) + "' in expression", t.at, t.text.size());
    }
    if (is("(")) {
      Depth guard(*this);
      next();
      f = expression(kTernary);
      expect(")");
      return f;
    }
    fail(Code::SYNTAX, t.kind == Tok::End ? "expression ends early" : "expected a value in expression");
  }

  static std::string takes(const LetDecl& let) {
    return let.name + " takes " + std::to_string(let.params.size()) + (let.params.size() == 1 ? " argument" : " arguments");
  }

  // A let with parameters: the arguments are written into its body, which is then compiled.
  Fragment pattern(const Token& t, const LetDecl& let) {
    expanded_ += text_.substr(copied_, t.at - copied_);
    copied_ = t.at;
    const size_t whole = expanded_.size();
    Fragment f;
    f.text = let.name + "(";
    std::vector<std::string> arguments;
    for (size_t i = 0; i < let.params.size(); ++i) {
      if (i != 0 && !is(",")) fail(Code::ARITY, takes(let));
      next();
      copied_ = tok_.at;
      const size_t mark = expanded_.size();
      const Fragment argument = expression(kTernary);
      check();
      expanded_ += text_.substr(copied_, tok_.at - copied_);
      copied_ = tok_.at;
      arguments.push_back(expanded_.substr(mark));
      f.text += (i != 0 ? "," : "") + argument.text;
    }
    if (!is(")")) fail(Code::ARITY, takes(let));
    const size_t end = tok_.at + 1;
    next();
    f.text += ")";
    std::string body;
    for (size_t i = 0; i < let.expanded.size();) {
      size_t e = i;
      if (isIdentStart(let.expanded[i]) || isDigit(let.expanded[i])) {
        while (e < let.expanded.size() && (isIdentStart(let.expanded[e]) || isDigit(let.expanded[e]))) ++e;
        const std::string_view word = std::string_view(let.expanded).substr(i, e - i);
        const auto at = std::find(let.params.begin(), let.params.end(), word);
        if (at != let.params.end()) body += "(" + arguments[static_cast<size_t>(at - let.params.begin())] + ")";
        else body += word;
      } else {
        body += let.expanded[e++];
      }
      i = e;
    }
    ExprCompile made = Parser(body, nullptr, params_).run();
    if (!made.result) failAt(made.error.code == Code::EXPR_LIMIT ? Code::EXPR_LIMIT : made.error.code, let.name + ": " + made.error.message, t.at, end - t.at);
    usesRegionVisits_ = usesRegionVisits_ || made.result->code.usesRegionVisits;
    f.ops = std::move(made.result->code.ops);
    expanded_.resize(whole);
    expanded_ += "(" + body + ")";
    copied_ = end;
    return f;
  }

  Fragment call(const Token& t) {
    Depth guard(*this);
    if (lets_ != nullptr)
      for (const auto& let : *lets_)
        if (let.name == t.text && !let.params.empty()) return pattern(t, let);
    for (const auto& entry : kCalls)
      if (entry.text == t.text) {
        next();
        Fragment f = expression(kTernary);
        check();
        if (!is(",")) fail(Code::ARITY, std::string(t.text) + " takes two arguments");
        next();
        const Fragment second = expression(kTernary);
        check();
        if (!is(")")) fail(Code::ARITY, std::string(t.text) + " takes two arguments");
        next();
        append(f.ops, second.ops);
        emit(f.ops, ExprOpCode::Call, static_cast<int32_t>(entry.call));
        f.text = std::string(t.text) + "(" + f.text + "," + second.text + ")";
        f.prec = kPrimary;
        return f;
      }
    for (const auto& entry : kFunctions)
      if (entry.text == t.text) {
        if (entry.arity == 0) return list(t, entry.op);
        static constexpr const char* counts[] = {"", " takes one argument", " takes two arguments", " takes three arguments", " takes four arguments"};
        static_assert(std::size(counts) == 5);  // one for every arity in kFunctions
        const std::string wrong = std::string(t.text) + counts[entry.arity];
        next();
        Fragment f = expression(kTernary);
        std::string text = std::string(t.text) + "(" + f.text;
        check();
        for (int i = 1; i < entry.arity; ++i) {
          if (!is(",")) fail(Code::ARITY, wrong);
          next();
          const Fragment more = expression(kTernary);
          append(f.ops, more.ops);
          text += "," + more.text;
          check();
        }
        if (!is(")")) fail(Code::ARITY, wrong);
        next();
        emit(f.ops, entry.op);
        f.text = text + ")";
        f.prec = kPrimary;
        return f;
      }
    failAt(Code::UNKNOWN_NAME, "unknown function '" + std::string(t.text) + "'", t.at, t.text.size());
  }

  Fragment list(const Token& t, ExprOpCode op) {
    const bool indexed = op == ExprOpCode::Sequence;
    Fragment f;
    f.text = std::string(t.text) + "(";
    int32_t count = 0;
    do {
      next();
      const Fragment item = expression(kTernary);
      check();
      append(f.ops, item.ops);
      if (count++ != 0) f.text += ",";
      f.text += item.text;
    } while (is(","));
    if (indexed && --count == 0) fail(Code::ARITY, "seq takes an index and at least one value");
    expect(")");
    emit(f.ops, op, count);
    f.text += ")";
    return f;
  }

  Fragment unary() {
    check();
    if (tok_.kind == Tok::Punct && (is("+") || is("-") || is("!") || is("~"))) {
      Depth guard(*this);
      const char c = tok_.text[0];
      next();
      Fragment f = unary();
      f.text = std::string(1, c) + wrap(f, kUnary);
      f.prec = kUnary;
      if (c == '-') emit(f.ops, ExprOpCode::Negate);
      if (c == '!') emit(f.ops, ExprOpCode::LogicalNot);
      if (c == '~') emit(f.ops, ExprOpCode::BitNot);
      return f;
    }
    return primary();
  }

  Fragment expression(int minimum) {
    Fragment left = unary();
    for (;;) {
      check();
      if (tok_.kind != Tok::Punct) return left;
      if (is("?")) {
        if (minimum > kTernary) return left;
        Depth guard(*this);
        next();
        const Fragment yes = expression(kTernary);
        expect(":");
        const Fragment no = expression(kTernary);
        left.text = wrap(left, kTernary + 1) + "?" + yes.text + ":" + no.text;
        left.prec = kTernary;
        const size_t test = left.ops.size();
        emit(left.ops, ExprOpCode::JumpIfZero);
        append(left.ops, yes.ops);
        const size_t skip = left.ops.size();
        emit(left.ops, ExprOpCode::Jump);
        left.ops[test].arg = static_cast<int32_t>(left.ops.size());
        append(left.ops, no.ops);
        left.ops[skip].arg = static_cast<int32_t>(left.ops.size());
        continue;
      }
      if (is("&&") || is("||")) {
        const bool conjunction = is("&&");
        const int prec = conjunction ? kAndAnd : kOrOr;
        if (prec < minimum) return left;
        next();
        const Fragment right = expression(prec + 1);
        left.text = wrap(left, prec) + (conjunction ? "&&" : "||") + wrap(right, prec + 1);
        left.prec = prec;
        logical(left.ops, right.ops, conjunction);
        continue;
      }
      const Binary* found = nullptr;
      for (const auto& b : kBinary)
        if (is(b.text)) found = &b;
      if (found == nullptr || found->prec < minimum) return left;
      next();
      const Fragment right = expression(found->prec + 1);
      left.text = wrap(left, found->prec) + std::string(found->text) + wrap(right, found->prec + 1);
      left.prec = found->prec;
      append(left.ops, right.ops);
      emit(left.ops, found->op);
    }
  }

  void logical(std::vector<ExprOp>& ops, const std::vector<ExprOp>& right, bool conjunction) {
    // a&&b: a JZ F, b JZ F, 1, JMP end, F: 0        a||b: a JZ B, 1, JMP end, B: b, 0, !=
    const size_t first = ops.size();
    emit(ops, ExprOpCode::JumpIfZero);
    if (conjunction) {
      append(ops, right);
      const size_t second = ops.size();
      emit(ops, ExprOpCode::JumpIfZero);
      emit(ops, ExprOpCode::Push, 1);
      const size_t skip = ops.size();
      emit(ops, ExprOpCode::Jump);
      ops[first].arg = ops[second].arg = static_cast<int32_t>(ops.size());
      emit(ops, ExprOpCode::Push, 0);
      ops[skip].arg = static_cast<int32_t>(ops.size());
    } else {
      emit(ops, ExprOpCode::Push, 1);
      const size_t skip = ops.size();
      emit(ops, ExprOpCode::Jump);
      ops[first].arg = static_cast<int32_t>(ops.size());
      append(ops, right);
      emit(ops, ExprOpCode::Push, 0);
      emit(ops, ExprOpCode::Ne);
      ops[skip].arg = static_cast<int32_t>(ops.size());
    }
  }

  std::string_view text_;
  const std::vector<LetDecl>* lets_;
  const std::vector<std::string>* params_;
  size_t pos_ = 0;
  std::string expanded_;  // source so far with lets written out, up to copied_
  size_t copied_ = 0;
  Token tok_;
  std::string lexError_;
  int depth_ = 0;
  bool usesRegionVisits_ = false;
};

}  // namespace

ExprCompile compileExpr(std::string_view text, const std::vector<LetDecl>* lets, const std::vector<std::string>* params) {
  return Parser(text, lets, params).run();
}

bool isExprWord(std::string_view word) {
  const auto listed = [word](const auto& table) {
    for (const auto& entry : table)
      if (entry.text == word) return true;
    return false;
  };
  return registerIndex(word) >= 0 || listed(kNames) || listed(kCalls) || listed(kFunctions);
}

bool verifyExpr(const ExprCode& code) {
  // Jumps only go forward, so one pass sees every predecessor before its target.
  const size_t n = code.ops.size();
  if (n == 0 || n > kMaxExprOps) return false;
  std::array<int, kMaxExprOps + 1> depth{};
  depth.fill(-1);
  depth[0] = 0;
  const auto flow = [&](size_t to, int d) {
    if (to > n || (depth[to] != -1 && depth[to] != d)) return false;
    depth[to] = d;
    return true;
  };
  for (size_t i = 0; i < n; ++i) {
    const int d = depth[i];
    if (d < 0) return false;  // unreachable code is never generated
    const ExprOp op = code.ops[i];
    int need = 0, delta = 0;
    switch (op.op) {
      case ExprOpCode::Push: delta = 1; break;
      case ExprOpCode::Name:
        if (op.arg < 0 || op.arg > static_cast<int32_t>(ExprName::Beat)) return false;
        delta = 1; break;
      case ExprOpCode::Register:
        if (op.arg < 0 || op.arg > 15) return false;
        delta = 1; break;
      case ExprOpCode::Call:
        if (op.arg < 0 || op.arg > static_cast<int32_t>(ExprCall::Visits)) return false;
        need = 2; delta = -1; break;
      case ExprOpCode::Negate: case ExprOpCode::LogicalNot: case ExprOpCode::BitNot:
      case ExprOpCode::Abs: case ExprOpCode::Random: case ExprOpCode::Chance: need = 1; break;
      case ExprOpCode::Every: case ExprOpCode::Bounce: case ExprOpCode::ScaleFifths: case ExprOpCode::ScaleOctaves:
      case ExprOpCode::Bit: case ExprOpCode::Lfsr:
        need = 2; delta = -1; break;
      case ExprOpCode::Ramp: need = 4; delta = -3; break;
      case ExprOpCode::Sequence: case ExprOpCode::Pick:
        if (op.arg < 1 || op.arg > static_cast<int32_t>(kMaxExprOps)) return false;
        need = op.arg + (op.op == ExprOpCode::Sequence ? 1 : 0);
        delta = 1 - need; break;
      case ExprOpCode::Euclid: case ExprOpCode::Clamp: case ExprOpCode::Wrap: case ExprOpCode::Fold: case ExprOpCode::Rotate: need = 3; delta = -2; break;
      case ExprOpCode::JumpIfZero: need = 1; delta = -1; break;
      case ExprOpCode::Jump: break;
      default:
        if (op.op > ExprOpCode::Random) return false;
        need = 2; delta = -1; break;
    }
    if (d < need) return false;
    if (op.op == ExprOpCode::Jump || op.op == ExprOpCode::JumpIfZero) {
      if (op.arg <= static_cast<int32_t>(i) || !flow(static_cast<size_t>(op.arg), d + delta)) return false;
      if (op.op == ExprOpCode::Jump) continue;
    }
    if (!flow(i + 1, d + delta)) return false;
  }
  return depth[n] == 1;
}

namespace {
// Spreads the hits as evenly as the steps allow, starting with one on step 0.
int32_t euclid(int32_t hits, int32_t steps, int32_t index) {
  if (hits < 1 || steps < 1) return 0;
  int64_t i = index % steps;
  if (i < 0) i += steps;
  return i * hits % steps < hits;
}
// From `from` on step 0 to `to` on the last step, then again.
int32_t ramp(int32_t index, int32_t steps, int32_t from, int32_t to) {
  if (steps < 2) return from;
  int64_t i = index % steps;
  if (i < 0) i += steps;
  return static_cast<int32_t>(static_cast<uint32_t>(static_cast<uint64_t>(from + (static_cast<int64_t>(to) - from) * i / (steps - 1))));
}
// value carried round from high back to low, both ends included.
int32_t wrapInto(int32_t value, int32_t low, int32_t high) {
  const int64_t count = static_cast<int64_t>(high) - low + 1;
  if (count < 1) return low;
  int64_t i = (static_cast<int64_t>(value) - low) % count;
  if (i < 0) i += count;
  return static_cast<int32_t>(low + i);
}
// value reflected at low and high, like a ball between two walls.
int32_t foldInto(int32_t value, int32_t low, int32_t high) {
  const int64_t span = static_cast<int64_t>(high) - low;
  if (span < 1) return low;
  int64_t i = (static_cast<int64_t>(value) - low) % (2 * span);
  if (i < 0) i += 2 * span;
  return static_cast<int32_t>(low + (i <= span ? i : 2 * span - i));
}
// The low width bits of a word. Widths outside 1 to 32 are brought into that range.
uint32_t lowBits(int32_t width) { return width >= 32 ? 0xffffffffu : (1u << std::max(width, 1)) - 1u; }
// The low width bits of value turned left by a number of places, or right if it is negative.
int32_t rotate(int32_t value, int32_t by, int32_t width) {
  const int32_t w = std::min(std::max(width, 1), 32);
  const uint32_t v = static_cast<uint32_t>(value) & lowBits(w);
  int32_t s = by % w;
  if (s < 0) s += w;
  if (s == 0) return static_cast<int32_t>(v);
  return static_cast<int32_t>(((v << s) | (v >> (w - s))) & lowBits(w));
}
// One step of a shift register that visits every value of its width but 0 before it repeats.
// Each entry is a tap mask checked to give the full cycle. 0 has no successor, so it counts as 1.
int32_t lfsrStep(int32_t value, int32_t width) {
  static constexpr uint32_t kTaps[33] = {0, 0, 0x3, 0x6, 0xC, 0x14, 0x30, 0x60, 0xB8, 0x110, 0x240, 0x500, 0xE08, 0x1C80, 0x3802,
      0x6000, 0xD008, 0x12000, 0x20400, 0x72000, 0x90000, 0x140000, 0x300000, 0x420000, 0xE10000, 0x1200000, 0x2000023,
      0x4000013, 0x9000000, 0x14000000, 0x20000029, 0x48000000, 0x80200003};
  const int32_t w = std::min(std::max(width, 2), 32);
  uint32_t v = static_cast<uint32_t>(value) & lowBits(w);
  if (v == 0) v = 1;
  return static_cast<int32_t>((v >> 1) ^ ((v & 1u) ? kTaps[w] : 0u));
}
// 0 up to steps-1 and back down without repeating the ends.
int32_t bounce(int32_t index, int32_t steps) {
  if (steps < 2) return 0;
  const int64_t period = 2 * static_cast<int64_t>(steps) - 2;
  int64_t i = index % period;
  if (i < 0) i += period;
  return static_cast<int32_t>(i < steps ? i : period - i);
}
// A step of the seven-note scale as fifths and octaves from its first note. Step 0 of every
// mode is 0,0. Mode 0 is major; each further mode starts one step higher in the major scale.
// Pitch folds the fifths into one octave above the root, so the seven steps of an octave
// already rise in order and the octave count is only the whole octaves of the step.
struct ScaleStep { int64_t fifths, octaves; };
ScaleStep majorStep(int64_t step) {
  static constexpr int fifths[7] = {0, 2, 4, -1, 1, 3, 5};
  int64_t r = step % 7, q = step / 7;
  if (r < 0) { r += 7; --q; }
  return {fifths[r], q};
}
ScaleStep scaleStep(int32_t degree, int32_t mode) {
  int64_t m = mode % 7;
  if (m < 0) m += 7;
  const ScaleStep at = majorStep(static_cast<int64_t>(degree) + m), base = majorStep(m);
  int64_t q = degree / 7;
  if (degree % 7 < 0) --q;
  return {at.fifths - base.fifths, q};
}
}  // namespace

int32_t evalExpr(const ExprCode& code, ExprEnv& env) {
  std::array<int32_t, kMaxExprOps + 1> stack{};
  size_t top = 0;
  for (size_t pc = 0; pc < code.ops.size(); ++pc) {
    const ExprOp op = code.ops[pc];
    switch (op.op) {
      case ExprOpCode::Push: stack[top++] = op.arg; continue;
      case ExprOpCode::Name: stack[top++] = env.name(static_cast<ExprName>(op.arg)); continue;
      case ExprOpCode::Register: stack[top++] = env.reg(op.arg); continue;
      case ExprOpCode::Negate: stack[top - 1] = wrapNeg(stack[top - 1]); continue;
      case ExprOpCode::LogicalNot: stack[top - 1] = stack[top - 1] == 0; continue;
      case ExprOpCode::BitNot: stack[top - 1] = low32(~word(stack[top - 1])); continue;
      case ExprOpCode::Abs: if (stack[top - 1] < 0) stack[top - 1] = wrapNeg(stack[top - 1]); continue;
      case ExprOpCode::Random: stack[top - 1] = env.random(stack[top - 1]); continue;
      case ExprOpCode::Sequence: {
        top -= static_cast<size_t>(op.arg);
        const int32_t i = stack[top - 1] % op.arg;  // negative indexes count back from the end
        stack[top - 1] = stack[top + static_cast<size_t>(i < 0 ? i + op.arg : i)];
        continue;
      }
      case ExprOpCode::Euclid:
        top -= 2;
        stack[top - 1] = euclid(stack[top - 1], stack[top], stack[top + 1]);
        continue;
      case ExprOpCode::Chance: stack[top - 1] = env.random(100) < stack[top - 1]; continue;  // always draws
      case ExprOpCode::Ramp:
        top -= 3;
        stack[top - 1] = ramp(stack[top - 1], stack[top], stack[top + 1], stack[top + 2]);
        continue;
      case ExprOpCode::Wrap:
        top -= 2;
        stack[top - 1] = wrapInto(stack[top - 1], stack[top], stack[top + 1]);
        continue;
      case ExprOpCode::Bit: {
        --top;
        const int32_t i = stack[top];
        stack[top - 1] = i >= 0 && i < 32 ? static_cast<int32_t>((static_cast<uint32_t>(stack[top - 1]) >> i) & 1u) : 0;
        continue;
      }
      case ExprOpCode::Lfsr:
        --top;
        stack[top - 1] = lfsrStep(stack[top - 1], stack[top]);
        continue;
      case ExprOpCode::Rotate:
        top -= 2;
        stack[top - 1] = rotate(stack[top - 1], stack[top], stack[top + 1]);
        continue;
      case ExprOpCode::Fold:
        top -= 2;
        stack[top - 1] = foldInto(stack[top - 1], stack[top], stack[top + 1]);
        continue;
      case ExprOpCode::Clamp:
        top -= 2;
        stack[top - 1] = std::min(std::max(stack[top - 1], stack[top]), stack[top + 1]);
        continue;
      case ExprOpCode::Pick:
        top -= static_cast<size_t>(op.arg);
        stack[top] = stack[top + static_cast<size_t>(env.random(op.arg))];
        ++top;
        continue;
      case ExprOpCode::Jump: pc = static_cast<size_t>(op.arg) - 1; continue;
      case ExprOpCode::JumpIfZero:
        if (stack[--top] == 0) pc = static_cast<size_t>(op.arg) - 1;
        continue;
      default: break;
    }
    const int32_t r = stack[--top];
    int32_t& l = stack[top - 1];
    bool zero = false;
    switch (op.op) {
      case ExprOpCode::Call: l = env.call(static_cast<ExprCall>(op.arg), l, r); break;
      case ExprOpCode::Add: l = wrapAdd(l, r); break;
      case ExprOpCode::Sub: l = wrapSub(l, r); break;
      case ExprOpCode::Mul: l = wrapMul(l, r); break;
      case ExprOpCode::Div: l = divide(l, r, zero); break;
      case ExprOpCode::Rem: l = remainder(l, r, zero); break;
      case ExprOpCode::Shl: l = shiftLeft(l, r); break;
      case ExprOpCode::Shr: l = shiftRight(l, r); break;
      case ExprOpCode::Lt: l = l < r; break;
      case ExprOpCode::Le: l = l <= r; break;
      case ExprOpCode::Gt: l = l > r; break;
      case ExprOpCode::Ge: l = l >= r; break;
      case ExprOpCode::Eq: l = l == r; break;
      case ExprOpCode::Ne: l = l != r; break;
      case ExprOpCode::And: l = low32(word(l) & word(r)); break;
      case ExprOpCode::Xor: l = low32(word(l) ^ word(r)); break;
      case ExprOpCode::Or: l = low32(word(l) | word(r)); break;
      case ExprOpCode::Min: l = l < r ? l : r; break;
      case ExprOpCode::Every: l = l >= 1 && r % l == 0; break;
      case ExprOpCode::Bounce: l = bounce(l, r); break;
      case ExprOpCode::ScaleFifths: l = static_cast<int32_t>(scaleStep(l, r).fifths); break;
      case ExprOpCode::ScaleOctaves: l = static_cast<int32_t>(scaleStep(l, r).octaves); break;
      case ExprOpCode::Max: l = l > r ? l : r; break;
      default: break;
    }
    if (zero) env.divideByZero();
  }
  return stack[0];
}

}  // namespace helix
