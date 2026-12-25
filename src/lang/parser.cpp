#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

#include "helix/program.hpp"
#include "helix/text.hpp"

namespace helix {

int InstrumentDecl::findParam(int32_t name) const {
  for (size_t i = 0; i < params.size(); ++i)
    if (params[i].name == name) return static_cast<int>(i);
  return -1;
}

bool OperandTuple::usesRegionVisits() const {
  return std::any_of(args.begin(), args.end(), [](const Operand& a) { return a.expr.usesRegionVisits; });
}

namespace {

bool isBlank(char c) { return c == ' ' || c == '\t'; }
bool isIdentStart(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool isIdentPart(char c) { return isIdentStart(c) || (c >= '0' && c <= '9'); }
bool isIdentifier(std::string_view s) {
  return !s.empty() && isIdentStart(s[0]) && std::all_of(s.begin(), s.end(), isIdentPart);
}
std::string_view trim(std::string_view s) {
  while (!s.empty() && isBlank(s.front())) s.remove_prefix(1);
  while (!s.empty() && isBlank(s.back())) s.remove_suffix(1);
  return s;
}

// Thrown for one malformed construct. The driver records it and moves to the next line.
struct ParseError { Diagnostic diagnostic; };

struct Line {
  std::string_view text;  // without terminator or comment
  std::string_view comment;
  uint32_t offset = 0, number = 1;

  SourceSpan span(size_t at, size_t length) const {
    SourceSpan s;
    at = std::min(at, text.size());
    s.offset = offset + static_cast<uint32_t>(at);
    s.length = static_cast<uint32_t>(std::min(length, text.size() - at));
    s.line = number;
    s.column = 1;
    for (size_t i = 0; i < at; ++i)
      if ((static_cast<unsigned char>(text[i]) & 0xC0u) != 0x80u) ++s.column;
    return s;
  }
  [[noreturn]] void fail(Code code, std::string message, size_t at, size_t length = 1) const {
    throw ParseError{Diagnostic{code, Severity::Error, std::move(message), span(at, length)}};
  }
};

struct Word {
  std::string_view text;
  size_t at = 0;
  bool isQuoted = false;
  std::string value;  // unescaped contents for quoted words
};

std::vector<Word> splitWords(const Line& line) {
  std::vector<Word> out;
  size_t i = 0;
  while (i < line.text.size()) {
    if (isBlank(line.text[i])) { ++i; continue; }
    Word w;
    w.at = i;
    if (line.text[i] == '"') {
      w.isQuoted = true;
      size_t e = i + 1;
      bool closed = false;
      while (e < line.text.size()) {
        const char c = line.text[e++];
        if (c == '"') { closed = true; break; }
        if (c == '\\') {
          if (e >= line.text.size() || (line.text[e] != '"' && line.text[e] != '\\'))
            line.fail(Code::SYNTAX, "only \\\" and \\\\ escapes are supported", e - 1);
          w.value += line.text[e++];
        } else {
          w.value += c;
        }
      }
      if (!closed) line.fail(Code::SYNTAX, "unterminated string", i, line.text.size() - i);
      if (e < line.text.size() && !isBlank(line.text[e])) line.fail(Code::SYNTAX, "expected whitespace after string", e);
      w.text = line.text.substr(i, e - i);
      i = e;
    } else {
      size_t e = i;
      while (e < line.text.size() && !isBlank(line.text[e])) ++e;
      w.text = line.text.substr(i, e - i);
      i = e;
    }
    out.push_back(std::move(w));
  }
  return out;
}

struct NameTables {
  std::unordered_map<std::string_view, int32_t> instruments, params, barriers;
  const std::vector<LetDecl>* lets;
  explicit NameTables(const Program& p) : lets(&p.lets) {
    for (size_t i = 0; i < p.instruments.size(); ++i) instruments.emplace(p.instruments[i].alias, static_cast<int32_t>(i));
    for (size_t i = 0; i < p.paramNames.size(); ++i) params.emplace(p.paramNames[i], static_cast<int32_t>(i));
    for (size_t i = 0; i < p.barriers.size(); ++i) barriers.emplace(p.barriers[i].name, static_cast<int32_t>(i));
  }
};

struct ParsedCell { Cell cell; std::optional<OperandTuple> tuple; };

// Scans one cell token starting at `at` and advances past it.
class CellScanner {
 public:
  CellScanner(const Line& line, const NameTables& names) : line_(line), names_(names) {}

  ParsedCell scan(size_t& at) {
    const size_t start = at;
    ParsedCell out;
    if (at < line_.text.size() && line_.text[at] == '[') data(at, out.cell);
    instruction(at, out);
    if (!cellAllowed(out.cell))
      line_.fail(Code::BAD_CELL, "white and black cells allow only a dot with value zero", start, at - start);
    return out;
  }

 private:
  void data(size_t& at, Cell& cell) {
    const size_t open = at;
    const size_t close = line_.text.find(']', at);
    if (close == std::string_view::npos) line_.fail(Code::SYNTAX, "unterminated cell data", open, line_.text.size() - open);
    const std::string_view body = line_.text.substr(at + 1, close - at - 1);
    const size_t comma = body.find(',');
    const std::string_view colour = trim(body.substr(0, comma));
    if (colour == "white") cell.colour = kWhite;
    else if (colour == "black") cell.colour = kBlack;
    else if (colour == "grey") cell.colour = kGrey;
    else {
      const size_t dot = colour.find('.');
      if (dot == std::string_view::npos) line_.fail(Code::BAD_CELL, "expected white, black, grey or hue.lightness", open, close - open + 1);
      const auto hue = parseUnsigned(colour.substr(0, dot), 11);
      const auto light = parseUnsigned(colour.substr(dot + 1), 2);
      if (!hue || !light) line_.fail(Code::BAD_CELL, "hue must be 0-11 and lightness 0-2", open, close - open + 1);
      cell.colour = chromatic(static_cast<int>(*hue), static_cast<int>(*light));
    }
    if (comma != std::string_view::npos) {
      std::string_view number = trim(body.substr(comma + 1));
      const bool negative = !number.empty() && number.front() == '-';
      if (negative || (!number.empty() && number.front() == '+')) number.remove_prefix(1);
      const auto magnitude = parseUnsigned(number, negative ? 2147483648u : 2147483647u);
      if (!magnitude) line_.fail(Code::BAD_CELL, "cell value must be a signed 32-bit integer", open, close - open + 1);
      const auto wide = static_cast<int64_t>(*magnitude);
      cell.value = static_cast<int32_t>(negative ? -wide : wide);
    }
    at = close + 1;
  }

  void instruction(size_t& at, ParsedCell& out) {
    const std::string_view text = line_.text;
    if (at >= text.size() || isBlank(text[at])) line_.fail(Code::SYNTAX, "expected an instruction", at);
    if (text[at] == '{') {
      const size_t close = text.find('}', at);
      if (close == std::string_view::npos) line_.fail(Code::SYNTAX, "unterminated braced expression", at, text.size() - at);
      OperandTuple tuple;
      tuple.opcode = static_cast<uint16_t>(Op::Expr);
      tuple.text = full_ = "{";
      tuple.args.push_back(expression(at + 1, close, tuple.text));
      finish(tuple, "}");
      out.cell.opcode = tuple.opcode;
      out.tuple = std::move(tuple);
      at = close + 1;
      return;
    }
    size_t e = at;
    if (isIdentStart(text[at])) {
      while (e < text.size() && isIdentPart(text[e])) ++e;
    } else {
      const auto lead = static_cast<unsigned char>(text[at]);
      e += lead < 0x80 ? 1u : lead < 0xE0 ? 2u : lead < 0xF0 ? 3u : 4u;
      e = std::min(e, text.size());
    }
    const std::string_view word = text.substr(at, e - at);
    const OpInfo* info = findOpcode(word);
    if (info == nullptr) line_.fail(Code::UNKNOWN_NAME, "unknown instruction '" + std::string(word) + "'", at, e - at);
    const size_t wordAt = at;
    at = e;
    out.cell.opcode = info->id;
    if (at < text.size() && text[at] == '(') {
      arguments(wordAt, at, *info, out);
    } else if (info->requiresOperands()) {
      line_.fail(Code::ARITY, std::string(word) + " requires arguments", wordAt, word.size());
    }
  }

  void arguments(size_t wordAt, size_t& at, const OpInfo& info, ParsedCell& out) {
    const std::string_view text = line_.text;
    std::vector<std::pair<size_t, size_t>> parts;
    int depth = 0;
    size_t start = at + 1, i = at;
    for (; i < text.size(); ++i) {
      if (text[i] == '(') ++depth;
      else if (text[i] == ')' && --depth == 0) break;
      else if (text[i] == ',' && depth == 1) {
        parts.emplace_back(start, i);
        start = i + 1;
      }
    }
    if (i >= text.size()) line_.fail(Code::SYNTAX, "unterminated argument list", wordAt, text.size() - wordAt);
    parts.emplace_back(start, i);
    at = i + 1;
    std::string_view signature = info.signature;
    if (!signature.empty() && signature.front() == '?') signature.remove_prefix(1);
    if (signature.empty()) line_.fail(Code::ARITY, std::string(info.spelling) + " takes no arguments", wordAt, at - wordAt);
    if (parts.size() != signature.size())
      line_.fail(Code::ARITY, std::string(info.spelling) + " takes " + std::to_string(signature.size()) + " argument(s)", wordAt, at - wordAt);
    OperandTuple tuple;
    tuple.opcode = info.id;
    tuple.text = full_ = std::string(info.spelling) + "(";
    for (size_t p = 0; p < parts.size(); ++p) {
      if (p != 0) { tuple.text += ","; full_ += ","; }
      tuple.args.push_back(argument(signature[p], parts[p].first, parts[p].second, tuple.text));
    }
    finish(tuple, ")");
    if (static_cast<Op>(info.id) == Op::Branch) {
      out.cell = branchCell(out.cell, tuple.args[0].index, tuple.args[1].index);
      return;
    }
    out.tuple = std::move(tuple);
  }

  void finish(OperandTuple& tuple, const char* close) {
    tuple.text += close;
    full_ += close;
    if (full_ != tuple.text) tuple.expanded = full_;
  }

  Operand argument(char kind, size_t from, size_t to, std::string& canonical) {
    if (kind == 'e') return expression(from, to, canonical);
    while (from < to && isBlank(line_.text[from])) ++from;
    while (to > from && isBlank(line_.text[to - 1])) --to;
    const std::string_view word = line_.text.substr(from, to - from);
    Operand a;
    const std::unordered_map<std::string_view, int32_t>* table = nullptr;
    const char* what = "";
    switch (kind) {
      case 'd':
        a.kind = Operand::Kind::Direction;
        a.index = parseDirection(word);
        if (a.index < 0) line_.fail(Code::UNKNOWN_NAME, "expected a direction, E SE S SW W NW N NE", from, to - from);
        canonical += word;
        full_ += word;
        return a;
      case 'i': a.kind = Operand::Kind::Instrument; table = &names_.instruments; what = "instrument"; break;
      case 'p': a.kind = Operand::Kind::Param; table = &names_.params; what = "parameter"; break;
      default: a.kind = Operand::Kind::Barrier; table = &names_.barriers; what = "barrier"; break;
    }
    const auto it = table->find(word);
    if (it == table->end())
      line_.fail(Code::UNKNOWN_NAME, std::string("unknown ") + what + " '" + std::string(word) + "'", from, to - from);
    a.index = it->second;
    canonical += word;
    full_ += word;
    return a;
  }

  Operand expression(size_t from, size_t to, std::string& canonical) {
    ExprCompile c = compileExpr(line_.text.substr(from, to - from), names_.lets);
    if (!c.result) line_.fail(c.error.code, c.error.message, from + c.error.offset, c.error.length);
    canonical += c.result->text;
    full_ += c.result->expanded;
    Operand a;
    a.expr = std::move(c.result->code);
    return a;
  }

  const Line& line_;
  const NameTables& names_;
  std::string full_;  // the instruction being read, with lets written out
};

void fillBranchPool(Program& p) {
  p.pool.resize(kBranchOperands + 1);
  for (int z = 0; z < 8; ++z)
    for (int n = 0; n < 8; ++n) {
      OperandTuple t;
      t.opcode = static_cast<uint16_t>(Op::Branch);
      t.args.resize(2);
      t.args[0].kind = t.args[1].kind = Operand::Kind::Direction;
      t.args[0].index = z;
      t.args[1].index = n;
      t.text = "BR(" + std::string(directionName(z)) + "," + std::string(directionName(n)) + ")";
      p.pool[branchOperand(z, n)] = std::move(t);
    }
}

class Compiler {
 public:
  explicit Compiler(std::string_view source) : source_(source) {}

  CompileResult run() {
    CompileResult out;
    program_ = std::make_shared<Program>();
    try {
      if (source_.size() > kMaxSourceBytes) fatal(Code::FILE_TOO_LARGE, "source exceeds 16 MiB");
      if (const auto bad = findInvalidUtf8(source_)) {
        SourceSpan s;
        s.offset = static_cast<uint32_t>(*bad);
        s.length = 1;
        s.line = 1 + static_cast<uint32_t>(std::count(source_.begin(), source_.begin() + static_cast<std::ptrdiff_t>(*bad), '\n'));
        throw ParseError{Diagnostic{Code::INVALID_UTF8, Severity::Error, "source is not valid UTF-8", s}};
      }
      parse();
    } catch (const ParseError& e) {
      errors_.push_back(e.diagnostic);
    }
    out.diagnostics = std::move(errors_);
    if (out.diagnostics.empty()) {
      program_->source = std::string(source_);
      out.program = std::move(program_);
    }
    return out;
  }

 private:
  static constexpr size_t kMaxReported = 100;

  [[noreturn]] void fatal(Code code, std::string message) {
    SourceSpan s;
    s.offset = static_cast<uint32_t>(std::min<size_t>(position_, std::numeric_limits<uint32_t>::max()));
    s.line = std::max(1u, lineNumber_);
    throw ParseError{Diagnostic{code, Severity::Error, std::move(message), s}};
  }

  // Fetches the next line that has content, recording comment lines in the layout.
  bool nextLine(Line& line, bool indented = false) {
    while (position_ < source_.size()) {
      size_t end = source_.find('\n', position_);
      const size_t next = end == std::string_view::npos ? source_.size() : end + 1;
      if (end == std::string_view::npos) end = source_.size();
      if (end > position_ && source_[end - 1] == '\r') --end;
      line = Line{};
      line.text = source_.substr(position_, end - position_);
      line.offset = static_cast<uint32_t>(position_);
      line.number = ++lineNumber_;
      position_ = next;
      bool inString = false;
      for (size_t i = 0; i < line.text.size(); ++i) {
        const char c = line.text[i];
        if (inString && c == '\\') ++i;
        else if (c == '"') inString = !inString;
        else if (!inString && c == '/' && i + 1 < line.text.size() && line.text[i + 1] == '/') {
          line.comment = trim(line.text.substr(i));
          line.text = line.text.substr(0, i);
          break;
        }
      }
      for (size_t i = 0; i < line.text.size(); ++i)
        if (static_cast<unsigned char>(line.text[i]) < 0x20 && line.text[i] != '\t')
          line.fail(Code::SYNTAX, "control character in source", i);
      if (!trim(line.text).empty()) return true;
      if (!line.comment.empty()) program_->layout.push_back({LineKind::Comment, 0, indented ? 1u : 0u, std::string(line.comment)});
    }
    return false;
  }

  void record(LineKind kind, const Line& line, size_t index = 0, size_t sub = 0) {
    program_->layout.push_back({kind, static_cast<uint32_t>(index), static_cast<uint32_t>(sub), std::string(line.comment)});
  }

  template <class F> void guarded(F&& f) {
    try {
      f();
    } catch (const ParseError& e) {
      errors_.push_back(e.diagnostic);
      if (errors_.size() >= kMaxReported) throw ParseError{Diagnostic{Code::SYNTAX, Severity::Error, "too many errors", e.diagnostic.span}};
    }
  }

  void parse() {
    Line line;
    if (!nextLine(line)) fatal(Code::BAD_VERSION, "expected 'helix 0.1'");
    const auto header = splitWords(line);
    if (header.size() != 2 || header[0].text != "helix") line.fail(Code::BAD_VERSION, "expected 'helix 0.1'", 0, line.text.size());
    if (header[1].text != "0.1") line.fail(Code::BAD_VERSION, "unsupported language version '" + std::string(header[1].text) + "'", header[1].at, header[1].text.size());
    record(LineKind::Header, line);
    fillBranchPool(*program_);
    bool grid = false;
    while (!grid && nextLine(line)) {
      guarded([&] {
        const auto words = splitWords(line);
        if (words[0].text == "grid") {
          if (words.size() != 2 || words[1].text != "{") line.fail(Code::SYNTAX, "expected 'grid {'", 0, line.text.size());
          grid = true;
          record(LineKind::GridOpen, line);
        } else {
          declaration(line, words);
        }
      });
    }
    if (!grid) fatal(Code::MISSING, "missing grid");
    if (!seen_[static_cast<size_t>(LineKind::Size)]) line.fail(Code::MISSING, "missing size declaration", 0, line.text.size());
    if (program_->walkers.empty()) errors_.push_back(Diagnostic{Code::MISSING, Severity::Error, "at least one walker is required", line.span(0, line.text.size())});
    if (program_->width == 0) return;  // the size itself was malformed and already reported
    resolveWalkers();
    rows();
    while (nextLine(line)) line.fail(Code::SYNTAX, "unexpected input after the grid", 0, line.text.size());
    if (errors_.empty()) checkStarts();
  }

  uint64_t unsignedWord(const Line& line, const Word& w, uint64_t low, uint64_t high, const char* what) {
    const auto v = parseUnsigned(w.text, high);
    if (!v || *v < low)
      line.fail(Code::OUT_OF_RANGE, std::string(what) + " must be an integer from " + std::to_string(low) + " to " + std::to_string(high), w.at, w.text.size());
    return *v;
  }
  double decimalWord(const Line& line, const Word& w, const char* what) {
    const auto v = parseDecimal(w.text);
    if (!v) line.fail(Code::SYNTAX, std::string(what) + " must be a finite decimal", w.at, w.text.size());
    return *v;
  }
  std::string identifier(const Line& line, const Word& w, const char* what) {
    if (!isIdentifier(w.text)) line.fail(Code::SYNTAX, std::string("expected ") + what, w.at, w.text.size());
    return std::string(w.text);
  }
  void arity(const Line& line, const std::vector<Word>& words, size_t low, size_t high, const char* usage) {
    if (words.size() < low || words.size() > high) line.fail(Code::ARITY, std::string("expected '") + usage + "'", 0, line.text.size());
  }
  void single(const Line& line, LineKind kind) {
    bool& seen = seen_[static_cast<size_t>(kind)];
    if (seen) line.fail(Code::DUPLICATE, "duplicate declaration", 0, line.text.size());
    seen = true;
    record(kind, line);
  }

  void declaration(const Line& line, const std::vector<Word>& w) {
    Program& p = *program_;
    const std::string_view key = w[0].text;
    if (key == "size") {
      single(line, LineKind::Size);
      arity(line, w, 3, 3, "size WIDTH HEIGHT");
      const auto width = unsignedWord(line, w[1], 1, kMaxDimension, "width");
      const auto height = unsignedWord(line, w[2], 1, kMaxDimension, "height");
      p.width = static_cast<int32_t>(width);
      p.height = static_cast<int32_t>(height);
    } else if (key == "origin") {
      single(line, LineKind::Origin);
      arity(line, w, 3, 3, "origin X Y");
      p.originX = static_cast<int32_t>(unsignedWord(line, w[1], 0, 1000000, "origin"));
      p.originY = static_cast<int32_t>(unsignedWord(line, w[2], 0, 1000000, "origin"));
    } else if (key == "root") {
      single(line, LineKind::Root);
      arity(line, w, 2, 2, "root HZ");
      p.root = decimalWord(line, w[1], "root");
      if (p.root < 1 || p.root > 20000) line.fail(Code::OUT_OF_RANGE, "root must be from 1 to 20000 Hz", w[1].at, w[1].text.size());
    } else if (key == "bpm") {
      single(line, LineKind::Bpm);
      arity(line, w, 2, 2, "bpm TEMPO");
      const std::string_view text = w[1].text;
      const size_t dot = text.find('.');
      const std::string_view fraction = dot == std::string_view::npos ? std::string_view("0") : text.substr(dot + 1);
      const auto whole = parseUnsigned(text.substr(0, dot), 999);
      const auto part = parseUnsigned(fraction, 999);
      if (!whole || !part || fraction.size() > 3) line.fail(Code::OUT_OF_RANGE, "bpm must be from 1 to 999 with at most three fractional digits", w[1].at, text.size());
      uint64_t milli = *part;
      for (size_t i = fraction.size(); i < 3; ++i) milli *= 10;
      milli += *whole * 1000;
      if (milli < 1000 || milli > 999000) line.fail(Code::OUT_OF_RANGE, "bpm must be from 1 to 999", w[1].at, text.size());
      p.milliBpm = static_cast<uint32_t>(milli);
    } else if (key == "ppqn") {
      single(line, LineKind::Ppqn);
      arity(line, w, 2, 2, "ppqn TICKS");
      p.ppqn = static_cast<uint32_t>(unsignedWord(line, w[1], 1, 15360, "ppqn"));
    } else if (key == "seed") {
      single(line, LineKind::Seed);
      arity(line, w, 2, 2, "seed WORD");
      p.seed = static_cast<uint32_t>(unsignedWord(line, w[1], 0, 0xffffffffu, "seed"));
    } else if (key == "boundary") {
      single(line, LineKind::BoundaryLine);
      arity(line, w, 2, 2, "boundary wrap|wall");
      if (w[1].text == "wrap") p.boundary = Boundary::Wrap;
      else if (w[1].text == "wall") p.boundary = Boundary::Wall;
      else line.fail(Code::UNKNOWN_NAME, "boundary must be wrap or wall", w[1].at, w[1].text.size());
    } else if (key == "collision") {
      single(line, LineKind::CollisionLine);
      arity(line, w, 2, 2, "collision MODE");
      bool found = false;
      for (int i = 0; i <= static_cast<int>(Collision::Mutate); ++i)
        if (collisionName(static_cast<Collision>(i)) == w[1].text) {
          p.collision = static_cast<Collision>(i);
          found = true;
        }
      if (!found) line.fail(Code::UNKNOWN_NAME, "collision must be PASS BOUNCE SWAP CROSS FUSE SPLIT or MUTATE", w[1].at, w[1].text.size());
    } else if (key == "barrier") {
      arity(line, w, 3, 3, "barrier NAME COUNT");
      BarrierDecl b;
      b.name = identifier(line, w[1], "a barrier name");
      for (const auto& other : p.barriers)
        if (other.name == b.name) line.fail(Code::DUPLICATE, "duplicate barrier '" + b.name + "'", w[1].at, w[1].text.size());
      b.count = static_cast<uint32_t>(unsignedWord(line, w[2], 1, 128, "barrier count"));
      record(LineKind::Barrier, line, p.barriers.size());
      p.barriers.push_back(std::move(b));
    } else if (key == "let") {
      if (w.size() < 3) line.fail(Code::ARITY, "expected 'let NAME EXPRESSION'", 0, line.text.size());
      LetDecl d;
      // NAME, or NAME(A,B) with no spaces for a pattern that takes arguments.
      const size_t open = w[1].text.find('(');
      Word head = w[1];
      head.text = w[1].text.substr(0, open);
      d.name = identifier(line, head, "a name");
      if (open != std::string_view::npos) {
        if (w[1].text.back() != ')') line.fail(Code::SYNTAX, "expected 'let NAME(A,B) EXPRESSION' with no spaces in the brackets", w[1].at, w[1].text.size());
        const std::string_view inside = w[1].text.substr(open + 1, w[1].text.size() - open - 2);
        for (size_t from = 0;; ) {
          const size_t comma = std::min(inside.find(',', from), inside.size());
          Word part = w[1];
          part.text = inside.substr(from, comma - from);
          part.at = w[1].at + open + 1 + from;
          std::string name = identifier(line, part, "a parameter name");
          const bool taken = isExprWord(name) || name == d.name || std::find(d.params.begin(), d.params.end(), name) != d.params.end() ||
                             std::any_of(p.lets.begin(), p.lets.end(), [&](const LetDecl& o) { return o.name == name; });
          if (taken) line.fail(Code::DUPLICATE, "'" + name + "' already has a meaning", part.at, part.text.size());
          if (d.params.size() >= kMaxLetParams) line.fail(Code::OUT_OF_RANGE, "at most 8 parameters", w[1].at, w[1].text.size());
          d.params.push_back(std::move(name));
          if (comma == inside.size()) break;
          from = comma + 1;
        }
      }
      if (isExprWord(d.name)) line.fail(Code::DUPLICATE, "'" + d.name + "' already has a meaning in expressions", w[1].at, w[1].text.size());
      for (const auto& other : p.lets)
        if (other.name == d.name) line.fail(Code::DUPLICATE, "duplicate let '" + d.name + "'", w[1].at, w[1].text.size());
      if (p.lets.size() >= kMaxLets) line.fail(Code::OUT_OF_RANGE, "at most 256 let lines", 0, line.text.size());
      ExprCompile c = compileExpr(line.text.substr(w[2].at), &p.lets, d.params.empty() ? nullptr : &d.params);
      if (!c.result) line.fail(c.error.code, c.error.message, w[2].at + c.error.offset, c.error.length);
      d.text = std::move(c.result->text);
      d.expanded = std::move(c.result->expanded);
      d.code = std::move(c.result->code);
      record(LineKind::Let, line, p.lets.size());
      p.lets.push_back(std::move(d));
    } else if (key == "walker") {
      arity(line, w, 6, 7, "walker NAME X Y DIRECTION MODE [INSTRUMENT]");
      WalkerDecl d;
      d.name = identifier(line, w[1], "a walker name");
      for (const auto& other : p.walkers)
        if (other.name == d.name) line.fail(Code::DUPLICATE, "duplicate walker '" + d.name + "'", w[1].at, w[1].text.size());
      d.x = static_cast<int32_t>(unsignedWord(line, w[2], 0, kMaxDimension - 1, "walker x"));
      d.y = static_cast<int32_t>(unsignedWord(line, w[3], 0, kMaxDimension - 1, "walker y"));
      d.dir = parseDirection(w[4].text);
      if (d.dir < 0) line.fail(Code::UNKNOWN_NAME, "expected a direction, E SE S SW W NW N NE", w[4].at, w[4].text.size());
      if (w[5].text == "ABSOLUTE") d.mode = Mode::Absolute;
      else if (w[5].text == "RELATIVE") d.mode = Mode::Relative;
      else if (w[5].text == "FREE") d.mode = Mode::Free;
      else line.fail(Code::UNKNOWN_NAME, "mode must be ABSOLUTE RELATIVE or FREE", w[5].at, w[5].text.size());
      if (p.walkers.size() >= kMaxWalkers) line.fail(Code::OUT_OF_RANGE, "at most 128 walkers", 0, line.text.size());
      WalkerRef ref;
      ref.start = line.span(w[2].at, w[3].at + w[3].text.size() - w[2].at);
      if (w.size() == 7) {
        ref.alias = identifier(line, w[6], "an instrument alias");
        ref.span = line.span(w[6].at, w[6].text.size());
      }
      walkerRefs_.push_back(std::move(ref));
      record(LineKind::Walker, line, p.walkers.size());
      p.walkers.push_back(std::move(d));
    } else if (key == "instrument") {
      instrument(line, w);
    } else {
      line.fail(Code::UNKNOWN_NAME, "unknown declaration '" + std::string(key) + "'", w[0].at, w[0].text.size());
    }
  }

  void instrument(const Line& open, const std::vector<Word>& w) {
    Program& p = *program_;
    if (w.empty() || w.back().text != "{") open.fail(Code::SYNTAX, "expected '{' at the end of the instrument line", open.text.size() - 1);
    InstrumentDecl d;
    bool valid = false;
    const size_t index = p.instruments.size();
    record(LineKind::Instrument, open, index);
    guarded([&] {
      arity(open, w, 6, 6, "instrument ALIAS \"PATH\" \"NAME\" gated|oneshot|persistent {");
      d.alias = identifier(open, w[1], "an instrument alias");
      for (const auto& other : p.instruments)
        if (other.alias == d.alias) open.fail(Code::DUPLICATE, "duplicate instrument '" + d.alias + "'", w[1].at, w[1].text.size());
      if (!w[2].isQuoted || !w[3].isQuoted) open.fail(Code::SYNTAX, "instrument path and definition name must be quoted", w[2].at, w[2].text.size());
      d.path = w[2].value;
      d.definition = w[3].value;
      if (d.path.empty() || d.definition.empty() || d.definition.size() > 255) open.fail(Code::OUT_OF_RANGE, "instrument path and name must not be empty, names hold at most 255 bytes", w[2].at, w[2].text.size());
      if (d.path.front() == '/' || d.path.front() == '\\' || (d.path.size() > 1 && d.path[1] == ':')) open.fail(Code::OUT_OF_RANGE, "instrument path must be relative to the document", w[2].at, w[2].text.size());
      if (w[4].text == "gated") d.gated = true;
      else if (w[4].text == "persistent") d.gated = d.persistent = true;
      else if (w[4].text != "oneshot") open.fail(Code::UNKNOWN_NAME, "lifecycle must be gated, oneshot or persistent", w[4].at, w[4].text.size());
      valid = true;
    });
    Line line;
    bool closed = false;
    while (!closed && nextLine(line, true)) {
      guarded([&] {
        const auto b = splitWords(line);
        if (b.size() == 1 && b[0].text == "}") {
          closed = true;
          record(LineKind::InstrumentEnd, line, index);
          return;
        }
        binding(line, b, d, index);
      });
    }
    if (!closed) fatal(Code::SYNTAX, "unterminated instrument block");
    if (!valid) return;
    if (d.freq.empty()) open.fail(Code::MISSING, "instrument needs one freq binding", 0, open.text.size());
    if (d.gated == d.gate.empty()) open.fail(Code::MISSING, d.gated ? "gated and persistent instruments need a gate binding" : "oneshot instrument cannot bind gate", 0, open.text.size());
    if (!d.gated && !d.length.empty()) open.fail(Code::MISSING, "oneshot instrument cannot bind length", 0, open.text.size());
    p.instruments.push_back(std::move(d));
  }

  void binding(const Line& line, const std::vector<Word>& w, InstrumentDecl& d, size_t index) {
    const auto claim = [&](const Word& word) {
      std::string control = identifier(line, word, "a server control name");
      bool used = control == d.freq || control == d.gate || control == d.out || control == d.length;
      for (const auto& b : d.params) used = used || b.control == control;
      if (used) line.fail(Code::DUPLICATE, "server control '" + control + "' is bound twice", word.at, word.text.size());
      return control;
    };
    const auto once = [&](const std::string& slot) {
      if (!slot.empty()) line.fail(Code::DUPLICATE, "duplicate binding", 0, line.text.size());
    };
    const std::string_view key = w[0].text;
    if (key == "freq") {
      arity(line, w, 2, 2, "freq CONTROL");
      once(d.freq);
      d.freq = claim(w[1]);
      record(LineKind::BindFreq, line, index);
    } else if (key == "gate") {
      arity(line, w, 2, 2, "gate CONTROL");
      once(d.gate);
      d.gate = claim(w[1]);
      record(LineKind::BindGate, line, index);
    } else if (key == "length") {
      arity(line, w, 2, 2, "length CONTROL");
      once(d.length);
      d.length = claim(w[1]);
      record(LineKind::BindLength, line, index);
    } else if (key == "out") {
      arity(line, w, 3, 3, "out CONTROL BUS");
      once(d.out);
      d.outValue = static_cast<uint32_t>(unsignedWord(line, w[2], 0, 1000000, "bus"));
      d.out = claim(w[1]);
      record(LineKind::BindOut, line, index);
    } else if (key == "param") {
      arity(line, w, 6, 6, "param NAME CONTROL MIN MAX DEFAULT");
      ParamBinding b;
      b.logical = identifier(line, w[1], "a parameter name");
      for (const auto& other : d.params)
        if (other.logical == b.logical) line.fail(Code::DUPLICATE, "duplicate parameter '" + b.logical + "'", w[1].at, w[1].text.size());
      b.control = claim(w[2]);
      b.minimum = decimalWord(line, w[3], "minimum");
      b.maximum = decimalWord(line, w[4], "maximum");
      constexpr double limit = std::numeric_limits<float>::max();
      if (b.minimum > b.maximum || std::fabs(b.minimum) > limit || std::fabs(b.maximum) > limit)
        line.fail(Code::OUT_OF_RANGE, "parameter range needs min <= max within float32", w[3].at, w[4].at + w[4].text.size() - w[3].at);
      b.initial = static_cast<uint16_t>(unsignedWord(line, w[5], 0, 65535, "default"));
      auto& names = program_->paramNames;
      const auto it = std::find(names.begin(), names.end(), b.logical);
      b.name = static_cast<int32_t>(it - names.begin());
      if (it == names.end()) names.push_back(b.logical);
      record(LineKind::BindParam, line, index, d.params.size());
      d.params.push_back(std::move(b));
    } else {
      line.fail(Code::UNKNOWN_NAME, "unknown binding '" + std::string(key) + "'", w[0].at, w[0].text.size());
    }
  }

  void resolveWalkers() {
    for (size_t i = 0; i < program_->walkers.size(); ++i) {
      auto& d = program_->walkers[i];
      const auto& ref = walkerRefs_[i];
      if (d.x >= program_->width || d.y >= program_->height)
        errors_.push_back(Diagnostic{Code::BAD_START, Severity::Error, "walker '" + d.name + "' starts outside the grid", ref.start});
      if (ref.alias.empty()) continue;
      for (size_t k = 0; k < program_->instruments.size(); ++k)
        if (program_->instruments[k].alias == ref.alias) d.instrument = static_cast<int32_t>(k);
      if (d.instrument < 0)
        errors_.push_back(Diagnostic{Code::UNKNOWN_NAME, Severity::Error, "unknown instrument '" + ref.alias + "'", ref.span});
    }
  }

  void rows() {
    Program& p = *program_;
    const NameTables names(p);
    std::vector<Cell> cells;
    cells.reserve(static_cast<size_t>(p.width) * static_cast<size_t>(p.height));
    p.cellSpans.reserve(cells.capacity());
    std::unordered_map<std::string, uint32_t> interned;
    Line line;
    bool closed = false;
    int32_t row = 0;
    while (!closed && nextLine(line, true)) {
      if (trim(line.text) == "}") {
        closed = true;
        record(LineKind::GridClose, line);
        break;
      }
      guarded([&] {
        record(LineKind::Row, line, static_cast<size_t>(row));
        if (row++ >= p.height) line.fail(Code::GRID_SHAPE, "grid has more than " + std::to_string(p.height) + " rows", 0, line.text.size());
        CellScanner scanner(line, names);
        size_t at = 0;
        int32_t column = 0;
        while (at < line.text.size()) {
          if (isBlank(line.text[at])) { ++at; continue; }
          const size_t start = at;
          ParsedCell parsed = scanner.scan(at);
          if (at < line.text.size() && !isBlank(line.text[at])) line.fail(Code::SYNTAX, "expected whitespace between cells", at);
          if (column++ >= p.width) line.fail(Code::GRID_SHAPE, "row " + std::to_string(row - 1) + " has more than " + std::to_string(p.width) + " cells", start, at - start);
          if (parsed.tuple) {
            const auto [it, fresh] = interned.try_emplace(parsed.tuple->text, static_cast<uint32_t>(p.pool.size()));
            if (fresh) p.pool.push_back(std::move(*parsed.tuple));
            parsed.cell.operand = it->second;
          }
          cells.push_back(parsed.cell);
          p.cellSpans.push_back(line.span(start, at - start));
        }
        if (column != p.width)
          line.fail(Code::GRID_SHAPE, "row " + std::to_string(row - 1) + " has " + std::to_string(column) + " cells, expected " + std::to_string(p.width), 0, line.text.size());
      });
    }
    if (!closed) fatal(Code::SYNTAX, "unterminated grid");
    if (row != p.height && errors_.empty())
      line.fail(Code::GRID_SHAPE, "grid has " + std::to_string(row) + " rows, expected " + std::to_string(p.height), 0, line.text.size());
    if (errors_.empty()) p.grid = Grid(p.width, p.height, std::move(cells));
  }

  void checkStarts() {
    for (size_t i = 0; i < program_->walkers.size(); ++i) {
      const auto& d = program_->walkers[i];
      if (program_->grid.at(d.x, d.y).colour == kBlack)
        errors_.push_back(Diagnostic{Code::BAD_START, Severity::Error, "walker '" + d.name + "' starts on a black cell", walkerRefs_[i].start});
    }
  }

  struct WalkerRef { std::string alias; SourceSpan span, start; };
  std::string_view source_;
  size_t position_ = 0;
  uint32_t lineNumber_ = 0;
  std::shared_ptr<Program> program_;
  std::vector<Diagnostic> errors_;
  std::vector<WalkerRef> walkerRefs_;
  bool seen_[32] = {};
};

}  // namespace

CompileResult compile(std::string_view source) { return Compiler(source).run(); }

CellCompile compileCell(const Program& program, std::string_view text) {
  CellCompile out;
  Line line;
  line.text = text;
  try {
    if (findInvalidUtf8(text)) line.fail(Code::INVALID_UTF8, "cell is not valid UTF-8", 0, text.size());
    if (text.find_first_of("\r\n") != std::string_view::npos || text.find("//") != std::string_view::npos)
      line.fail(Code::SYNTAX, "a cell is one token on one line", 0, text.size());
    const NameTables names(program);
    size_t at = 0;
    ParsedCell parsed = CellScanner(line, names).scan(at);
    if (at != text.size()) line.fail(Code::SYNTAX, "unexpected input after the cell", at, text.size() - at);
    out.cell = parsed.cell;
    if (parsed.tuple) {
      for (uint32_t i = 1; i < program.pool.size(); ++i)
        if (program.pool[i].text == parsed.tuple->text) out.cell.operand = i;
      if (out.cell.operand == 0) out.tuple = std::move(parsed.tuple);
    }
    out.ok = true;
  } catch (const ParseError& e) {
    out.error = e.diagnostic;
  }
  return out;
}

}  // namespace helix
