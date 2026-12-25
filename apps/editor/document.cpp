#include "document.hpp"

#include <QFile>
#include <QSaveFile>
#include <QTextCursor>
#include <algorithm>
#include <map>

namespace helix::editor {
namespace {

const OperandTuple* tupleOf(const Program& p, const Cell& c) { return c.operand == 0 ? nullptr : &p.pool[c.operand]; }

std::vector<std::string> splitCells(const std::string& line) {
  std::vector<std::string> out;
  std::string current;
  int depth = 0;
  for (char c : line) {
    if (c == '(' || c == '[' || c == '{') ++depth;
    if (c == ')' || c == ']' || c == '}') --depth;
    if ((c == ' ' || c == '\t') && depth == 0) {
      if (!current.empty()) out.push_back(std::move(current));
      current.clear();
    } else {
      current += c;
    }
  }
  if (!current.empty()) out.push_back(std::move(current));
  return out;
}

}  // namespace

Document::Document(QTextDocument* text, QObject* parent) : QObject(parent), text_(text) {
  timer_.setSingleShot(true);
  timer_.setInterval(200);
  connect(&timer_, &QTimer::timeout, this, &Document::compileNow);
  connect(text_, &QTextDocument::contentsChange, this, [this](int, int removed, int added) {
    if (loading_ || (removed == 0 && added == 0)) return;
    stale_ = true;
    timer_.start();
  });
}

void Document::setSource(const QString& source, const QString& path) {
  loading_ = true;
  crlf_ = source.contains(QStringLiteral("\r\n"));
  QString text = source;
  text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
  text_->setPlainText(text);
  text_->clearUndoRedoStacks();
  text_->setModified(false);
  loading_ = false;
  path_ = path;
  stale_ = true;
  program_ = nullptr;  // an earlier document is not a fallback for this one
  compileNow();
}

bool Document::open(const QString& path, QString& error) {
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly)) { error = f.errorString(); return false; }
  if (f.size() > static_cast<qint64>(kMaxSourceBytes)) { error = tr("The file exceeds 16 MiB."); return false; }
  const QByteArray bytes = f.readAll();
  if (f.error() != QFileDevice::NoError) { error = f.errorString(); return false; }
  const QString text = QString::fromUtf8(bytes);
  if (text.toUtf8() != bytes) { error = tr("The file is not valid UTF-8."); return false; }
  setSource(text, path);
  return true;
}

bool Document::save(const QString& path, QString& error) {
  QSaveFile f(path);
  f.setDirectWriteFallback(false);
  QString text = source();
  if (crlf_) text.replace(QLatin1Char('\n'), QStringLiteral("\r\n"));
  const QByteArray bytes = text.toUtf8();
  if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit()) { error = f.errorString(); return false; }
  path_ = path;
  text_->setModified(false);
  return true;
}

void Document::compileNow() {
  timer_.stop();
  if (!stale_) return;
  stale_ = false;
  CompileResult r = compile(source().toStdString());
  diagnostics_ = std::move(r.diagnostics);
  good_ = r.program != nullptr;
  if (good_) program_ = std::move(r.program);
  Q_EMIT compiled(good_);
}

bool Document::isCurrent() {
  compileNow();
  return good_;
}

std::string Document::cellText(int x, int y) const {
  const Cell& c = program_->grid.at(x, y);
  return spellCell(c, tupleOf(*program_, c));
}

bool Document::setCells(const std::vector<CellText>& cells) {
  if (!isCurrent()) {
    Q_EMIT message(tr("Fix the source errors before editing the grid."));
    return false;
  }
  std::map<uint32_t, std::string> changes;  // by cell index, which is also source order
  for (const CellText& c : cells) {
    if (!program_->grid.contains(c.x, c.y)) {
      Q_EMIT message(tr("That does not fit inside the grid."));
      return false;
    }
    const CellCompile check = compileCell(*program_, c.text);
    if (!check.ok) {
      Q_EMIT message(QString::fromStdString(c.text + ": " + check.error.message));
      return false;
    }
    if (c.text != cellText(c.x, c.y)) changes[program_->grid.index(c.x, c.y)] = c.text;
  }
  if (changes.empty()) return true;
  // Spans are byte offsets. Map them to text positions in one pass, then replace backwards.
  struct Replacement { int at, length; QString text; };
  std::vector<Replacement> replacements;
  const std::string& bytes = program_->source;
  size_t byte = 0;
  int position = 0;
  const auto advance = [&](size_t to) {
    for (; byte < to; ++byte) {
      const auto u = static_cast<unsigned char>(bytes[byte]);
      if ((u & 0xC0u) != 0x80u) position += u >= 0xF0 ? 2 : 1;  // UTF-16 units
    }
    return position;
  };
  for (const auto& [index, text] : changes) {
    const SourceSpan& s = program_->cellSpans[index];
    const int from = advance(s.offset);
    replacements.push_back({from, advance(s.offset + s.length) - from, QString::fromStdString(text)});
  }
  QTextCursor cursor(text_);
  cursor.beginEditBlock();
  for (auto it = replacements.rbegin(); it != replacements.rend(); ++it) {
    cursor.setPosition(it->at);
    cursor.setPosition(it->at + it->length, QTextCursor::KeepAnchor);
    cursor.insertText(it->text);
  }
  cursor.endEditBlock();
  return isCurrent();
}

QString Document::copy(const QRect& r) const {
  std::string out;
  for (int y = r.top(); y <= r.bottom(); ++y) {
    for (int x = r.left(); x <= r.right(); ++x) out += (x == r.left() ? "" : " ") + cellText(x, y);
    out += "\n";
  }
  return QString::fromStdString(out);
}

bool Document::paste(QPoint at, const QString& text) {
  std::vector<CellText> cells;
  int y = at.y();
  for (const QString& line : text.split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
    int x = at.x();
    for (auto& cell : splitCells(line.trimmed().toStdString())) cells.push_back({x++, y, std::move(cell)});
    ++y;
  }
  if (cells.empty()) return false;
  return setCells(cells);
}

bool Document::rotate(const QRect& r, bool clockwise, QRect& result) {
  if (!isCurrent()) {
    Q_EMIT message(tr("Fix the source errors before editing the grid."));
    return false;
  }
  CellBlock b{r.width(), r.height(), {}};
  for (int y = r.top(); y <= r.bottom(); ++y)
    for (int x = r.left(); x <= r.right(); ++x) b.cells.push_back(program_->grid.at(x, y));
  for (int i = clockwise ? 1 : 3; i > 0; --i) b = transformBlock(b, Symmetry::Quarter);
  result = QRect(r.topLeft(), QSize(b.w, b.h));
  if (!QRect(0, 0, program_->width, program_->height).contains(result)) {
    Q_EMIT message(tr("The rotated selection does not fit inside the grid."));
    return false;
  }
  std::map<std::pair<int, int>, std::string> cells;
  for (int y = r.top(); y <= r.bottom(); ++y)
    for (int x = r.left(); x <= r.right(); ++x) cells[{y, x}] = ".";
  for (int j = 0; j < b.h; ++j)
    for (int i = 0; i < b.w; ++i) cells[{r.top() + j, r.left() + i}] = spellCell(b.at(i, j), tupleOf(*program_, b.at(i, j)));
  std::vector<CellText> list;
  for (auto& [at, text] : cells) list.push_back({at.second, at.first, std::move(text)});
  return setCells(list);
}

bool Document::sameDeclarations(const Program& a, const Program& b) {
  const auto text = [](const Program& p) {
    Program q;
    q.width = p.width; q.height = p.height; q.originX = p.originX; q.originY = p.originY;
    q.root = p.root; q.milliBpm = p.milliBpm; q.ppqn = p.ppqn; q.seed = p.seed;
    q.boundary = p.boundary; q.collision = p.collision;
    q.walkers = p.walkers; q.instruments = p.instruments; q.barriers = p.barriers;
    for (const LayoutLine& l : p.layout)
      if (l.kind != LineKind::Comment && l.kind != LineKind::Row) q.layout.push_back({l.kind, l.index, l.sub, {}});
    return formatProgram(q);
  };
  return text(a) == text(b);
}

std::vector<CellText> Document::changedCells(const Program& from, const Program& to) {
  std::vector<CellText> out;
  for (int32_t y = 0; y < to.height; ++y)
    for (int32_t x = 0; x < to.width; ++x) {
      const Cell &a = from.grid.at(x, y), &b = to.grid.at(x, y);
      const OperandTuple *s = tupleOf(from, a), *t = tupleOf(to, b);
      const bool same = a.opcode == b.opcode && a.colour == b.colour && a.value == b.value && (s == nullptr) == (t == nullptr) && (s == nullptr || s->text == t->text);
      if (!same) out.push_back({x, y, spellCell(b, t)});
    }
  return out;
}

}  // namespace helix::editor
