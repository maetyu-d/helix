#include "canvas.hpp"

#include <QFontDatabase>
#include <QFontInfo>
#include <QContextMenuEvent>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QToolTip>
#include "reference.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

namespace helix::editor {

QString viewName(View v) {
  static const char* names[] = {"Code", "Colour", "Harmony", "Memory", "Activity", "Topology", "State"};
  return QString::fromLatin1(names[static_cast<size_t>(v)]);
}

QFont fixedFont() {
  QFont f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
  if (!QFontInfo(f).fixedPitch()) f = QFont({"Menlo", "Consolas", "DejaVu Sans Mono", "Courier New"});
  f.setStyleHint(QFont::Monospace);
  return f;
}

namespace {
const QColor kInk(28, 28, 30), kSoft(98, 98, 106), kFaint(178, 178, 186), kRule(228, 228, 232), kEdge(190, 190, 198),
    kBackdrop(245, 245, 247), kAccent(37, 99, 235), kAlert(217, 45, 32);
bool isDark(const QColor& c) { return qGray(c.rgb()) < 128; }
}  // namespace

const QString kSeparators = QStringLiteral(",(+-*/%<>=&|?:");

// Breaks after commas, brackets and operators, and inside a word only when it fits no line.
QStringList wrapCall(const QString& text, qsizetype columns) {
  QStringList lines;
  qsizetype from = 0;
  while (from < text.size()) {
    qsizetype to = std::min(text.size(), from + columns);
    if (to < text.size()) {
      qsizetype at = to;
      while (at > from + 1 && !kSeparators.contains(text[at - 1])) --at;
      if (at > from + 1) to = at;
    }
    lines << text.mid(from, to - from);
    from = to;
  }
  return lines;
}

QColor paletteColour(uint8_t c) {
  if (c == kWhite) return Qt::white;
  if (c == kBlack) return kInk;
  if (!isChromatic(c)) return QColor(236, 236, 240);
  static constexpr int hue[12] = {0, 14, 32, 54, 80, 120, 164, 186, 210, 236, 272, 312};
  static constexpr int saturation[3] = {205, 170, 62}, value[3] = {150, 240, 255};  // softer than pure hues
  return QColor::fromHsv(hue[hueOf(c)], saturation[lightOf(c)], value[lightOf(c)]);
}

QString colourName(uint8_t c) {
  if (c == kGrey) return QStringLiteral("grey");
  if (c == kWhite) return QStringLiteral("white");
  if (c == kBlack) return QStringLiteral("black");
  static const char* hue[] = {"red", "vermilion", "orange", "yellow", "lime", "green", "turquoise", "cyan", "azure", "blue", "violet", "magenta"};
  static const char* light[] = {"dark", "normal", "light"};
  return QStringLiteral("%1 %2 %3.%4").arg(QLatin1String(hue[hueOf(c)]), QLatin1String(light[lightOf(c)])).arg(hueOf(c)).arg(lightOf(c));
}

Canvas::Canvas(QWidget* parent) : QAbstractScrollArea(parent) {
  setFocusPolicy(Qt::StrongFocus);
  setFrameShape(QFrame::NoFrame);
  viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
  setAccessibleName(tr("Grid"));
  setAccessibleDescription(tr("Command and arrow keys move the cell cursor, with Shift they extend the selection"));
}

void Canvas::setProgram(ProgramPtr p) {
  const bool resized = !program_ || !p || program_->width != p->width || program_->height != p->height;
  program_ = std::move(p);
  if (resized) {
    path_.clear();
    if (program_) {
      const auto clamp = [&](QPoint c) { return QPoint(std::clamp(c.x(), 0, program_->width - 1), std::clamp(c.y(), 0, program_->height - 1)); };
      anchor_ = clamp(anchor_);
      cursor_ = clamp(cursor_);
    }
    fitted_ ? fit() : updateRange();
  }
  announce();
  viewport()->update();
}

void Canvas::setState(const UiState& s, bool showRuntime) {
  state_ = s;
  runtime_ = showRuntime && program_ && s.program && s.program->width == program_->width && s.program->height == program_->height;
  viewport()->update();
}

void Canvas::addPath(const std::vector<PathStep>& steps) {
  constexpr size_t kKeep = 4000;
  path_.insert(path_.end(), steps.begin(), steps.end());
  if (path_.size() > kKeep) path_.erase(path_.begin(), path_.end() - static_cast<std::ptrdiff_t>(kKeep));
}

const Grid* Canvas::shownGrid() const {
  if (runtime_) return &state_.machine->grid;
  return program_ ? &program_->grid : nullptr;
}

const OperandTuple* Canvas::tuple(const Cell& c) const {
  if (c.operand == 0) return nullptr;
  const Program& p = runtime_ ? *state_.program : *program_;
  if (c.operand < p.pool.size()) return &p.pool[c.operand];
  const size_t extra = c.operand - p.pool.size();
  return runtime_ && extra < state_.machine->extraPool.size() ? state_.machine->extraPool[extra].get() : nullptr;
}

QString Canvas::spelling(const Cell& c, int x, int y) const {
  const OperandTuple* running = tuple(c);
  if (runtime_ && running != nullptr && program_ && program_->grid.contains(x, y)) {
    const Cell& written = program_->grid.at(x, y);
    if (written.operand != 0 && written.opcode == c.opcode && program_->pool[written.operand].meaning() == running->meaning())
      running = &program_->pool[written.operand];
  }
  return QString::fromStdString(spellInstruction(c, running));
}

QString Canvas::cellLabel(int x, int y) const {
  const Grid* g = shownGrid();
  if (g == nullptr || !g->contains(x, y)) return {};
  return spelling(g->at(x, y), x, y);
}

// The declared name of a walker that the piece started with. Forked walkers have none.
QString Canvas::walkerName(uint32_t id) const {
  const ProgramPtr& p = state_.program ? state_.program : program_;
  return p && id >= 1 && id <= p->walkers.size() ? QString::fromStdString(p->walkers[id - 1].name) : QString();
}

// Hovering shows what a cell holds in full, since a small cell may cut its arguments short.
QString Canvas::cellTip(int x, int y) const {
  const Grid* g = shownGrid();
  if (g == nullptr || !g->contains(x, y)) return {};
  const Cell& c = g->at(x, y);
  const QString label = spelling(c, x, y);
  QString what = explain(label);
  if (what.isEmpty()) what = QString::fromUtf8(opcodeInfo(c.opcode)->description.data(), static_cast<qsizetype>(opcodeInfo(c.opcode)->description.size()));
  else what = what.section(QStringLiteral(": "), 1);
  QStringList lines;
  lines << QStringLiteral("<b style='white-space:pre'>%1</b>").arg(label.toHtmlEscaped()) << what.toHtmlEscaped();
  QString facts = tr("Column %1, row %2").arg(x).arg(y);
  if (c.colour != kGrey) facts += tr(", colour %1").arg(colourName(c.colour));
  if (c.value != 0) facts += tr(", value %1").arg(c.value);
  lines << facts;
  QStringList here;
  if (state_.machine)
    for (const Walker& w : state_.machine->walkers)
      if (w.status == Status::Active && w.x == x && w.y == y) {
        const QString name = walkerName(w.id);
        here << (name.isEmpty() ? QString::number(w.id) : QStringLiteral("%1 (%2)").arg(name).arg(w.id));
      }
  if (!here.isEmpty()) lines << tr("Walker %1 is here", nullptr, static_cast<int>(here.size())).arg(here.join(QStringLiteral(", ")));
  if (breakpoints_.count({x, y}) != 0) lines << tr("Breakpoint");
  return lines.join(QStringLiteral("<br>"));
}

bool Canvas::viewportEvent(QEvent* e) {
  if (e->type() == QEvent::ToolTip) {
    auto* help = static_cast<QHelpEvent*>(e);
    const QPoint o = origin(), p = help->pos(), cell = cellAt(p);
    const QString tip = p.x() >= o.x() && p.y() >= o.y() ? cellTip(cell.x(), cell.y()) : QString();
    if (tip.isEmpty()) QToolTip::hideText();
    else QToolTip::showText(help->globalPos(), tip, viewport(), QRect(o + cell * cell_, QSize(cell_, cell_)));
    return true;
  }
  return QAbstractScrollArea::viewportEvent(e);
}

// A right-click acts on the cell under it, or on the selection if it is inside one.
void Canvas::contextMenuEvent(QContextMenuEvent* e) {
  if (!program_) return;
  QPoint where = e->globalPos();
  if (e->reason() == QContextMenuEvent::Mouse) {
    const QPoint o = origin(), cell = cellAt(e->pos());
    if (e->pos().x() < o.x() || e->pos().y() < o.y() || cell.x() >= program_->width || cell.y() >= program_->height) return;
    if (!selection().contains(cell)) setCursorCell(cell);
  } else {
    where = viewport()->mapToGlobal(origin() + cursor_ * cell_ + QPoint(cell_ / 2, cell_ / 2));
  }
  Q_EMIT menuRequested(where);
}

// ---- Navigation --------------------------------------------------------------------------

void Canvas::setView(View v) {
  if (view_ == v) return;
  view_ = v;
  viewport()->update();
  Q_EMIT viewChanged();
}

void Canvas::updateRange() {
  const int w = program_ ? program_->width * cell_ + 1 : 0, h = program_ ? program_->height * cell_ + 1 : 0;
  horizontalScrollBar()->setRange(0, std::max(0, w - viewport()->width()));
  verticalScrollBar()->setRange(0, std::max(0, h - viewport()->height()));
  horizontalScrollBar()->setPageStep(viewport()->width());
  verticalScrollBar()->setPageStep(viewport()->height());
  horizontalScrollBar()->setSingleStep(cell_);
  verticalScrollBar()->setSingleStep(cell_);
}

void Canvas::zoom(int steps) {
  static constexpr int sizes[] = {6, 8, 12, 16, 20, 24, 28, 32, 40, 48, 56, 64, 80, 96, 128};
  int at = static_cast<int>(std::lower_bound(std::begin(sizes), std::end(sizes), cell_) - std::begin(sizes));
  at = std::clamp(at + steps, 0, static_cast<int>(std::size(sizes)) - 1);
  const double fx = (horizontalScrollBar()->value() + viewport()->width() / 2.0) / cell_;
  const double fy = (verticalScrollBar()->value() + viewport()->height() / 2.0) / cell_;
  cell_ = sizes[at];
  fitted_ = false;
  updateRange();
  horizontalScrollBar()->setValue(static_cast<int>(fx * cell_ - viewport()->width() / 2.0));
  verticalScrollBar()->setValue(static_cast<int>(fy * cell_ - viewport()->height() / 2.0));
  viewport()->update();
}

void Canvas::fit() {
  cell_ = 40;
  fitted_ = true;
  constexpr int kMargin = 26;  // room for the row and column numbers
  if (program_) cell_ = std::clamp(std::min((viewport()->width() - 2 * kMargin) / program_->width, (viewport()->height() - 2 * kMargin) / program_->height), 40, 128);
  updateRange();
  viewport()->update();
}

void Canvas::pan(int dx, int dy) {
  horizontalScrollBar()->setValue(horizontalScrollBar()->value() + dx * cell_);
  verticalScrollBar()->setValue(verticalScrollBar()->value() + dy * cell_);
}

void Canvas::announce() {
  if (!program_) return;
  setAccessibleName(tr("Grid, column %1 row %2, %3").arg(cursor_.x()).arg(cursor_.y()).arg(cellLabel(cursor_.x(), cursor_.y())));
}

void Canvas::setCursorCell(QPoint c, bool extend) {
  if (!program_) return;
  c = {std::clamp(c.x(), 0, program_->width - 1), std::clamp(c.y(), 0, program_->height - 1)};
  cursor_ = c;
  if (!extend) anchor_ = c;
  const QRect cell(c.x() * cell_, c.y() * cell_, cell_, cell_);
  const auto reveal = [](QScrollBar* bar, int low, int high, int extent) {
    if (low < bar->value()) bar->setValue(low);
    else if (high > bar->value() + extent) bar->setValue(high - extent + 1);
  };
  reveal(horizontalScrollBar(), cell.left(), cell.right(), viewport()->width());
  reveal(verticalScrollBar(), cell.top(), cell.bottom(), viewport()->height());
  announce();
  viewport()->update();
  Q_EMIT cursorChanged();
}

void Canvas::moveCursor(int dx, int dy, bool extend) { setCursorCell(cursor_ + QPoint(dx, dy), extend); }

void Canvas::select(const QRect& r) {
  setCursorCell(r.topLeft());
  setCursorCell(r.bottomRight(), true);
}

// Where the grid's corner is drawn: centred while it is smaller than the view, scrolled otherwise.
QPoint Canvas::origin() const {
  const int w = program_ ? program_->width * cell_ + 1 : 0, h = program_ ? program_->height * cell_ + 1 : 0;
  const int vw = viewport()->width(), vh = viewport()->height();
  return {w <= vw ? (vw - w) / 2 : -horizontalScrollBar()->value(), h <= vh ? (vh - h) / 2 : -verticalScrollBar()->value()};
}

QPoint Canvas::cellCentre(int x, int y) const { return origin() + QPoint(x * cell_ + cell_ / 2, y * cell_ + cell_ / 2); }

QPoint Canvas::cellAt(QPoint p) const {
  const QPoint o = origin();
  return {std::max(0, p.x() - o.x()) / cell_, std::max(0, p.y() - o.y()) / cell_};
}

void Canvas::resizeEvent(QResizeEvent*) { fitted_ ? fit() : updateRange(); }

bool Canvas::focusNextPrevChild(bool next) { return next ? false : QAbstractScrollArea::focusNextPrevChild(false); }

void Canvas::keyPressEvent(QKeyEvent* e) {
  if (e->key() == Qt::Key_Tab && e->modifiers() == Qt::NoModifier) {
    setView(static_cast<View>((static_cast<int>(view_) + 1) % 7));
    return;
  }
  int dx = 0, dy = 0;
  switch (e->key()) {
    case Qt::Key_Left: dx = -1; break;
    case Qt::Key_Right: dx = 1; break;
    case Qt::Key_Up: dy = -1; break;
    case Qt::Key_Down: dy = 1; break;
    default: e->ignore(); return;
  }
  const bool extend = e->modifiers() & Qt::ShiftModifier;
  if (extend || (e->modifiers() & Qt::ControlModifier)) moveCursor(dx, dy, extend);
  else pan(dx, dy);
}

void Canvas::mousePressEvent(QMouseEvent* e) {
  if (e->button() != Qt::LeftButton) return;
  const bool brush = e->modifiers() & Qt::AltModifier;
  setCursorCell(cellAt(e->position().toPoint()), !brush && (e->modifiers() & Qt::ShiftModifier));
  if (brush) Q_EMIT brushRequested();
}
void Canvas::mouseMoveEvent(QMouseEvent* e) {
  if (!(e->buttons() & Qt::LeftButton)) return;
  if (!(e->modifiers() & Qt::AltModifier)) return setCursorCell(cellAt(e->position().toPoint()), true);
  const QPoint cell = cellAt(e->position().toPoint());
  if (cell == cursor_ && selection().size() == QSize(1, 1)) return;  // already painted
  setCursorCell(cell);
  Q_EMIT brushRequested();
}
void Canvas::mouseDoubleClickEvent(QMouseEvent* e) {
  if (e->button() == Qt::LeftButton) Q_EMIT editRequested();
}
void Canvas::wheelEvent(QWheelEvent* e) {
  if (e->modifiers() & Qt::ControlModifier) {
    if (e->angleDelta().y() != 0) zoom(e->angleDelta().y() > 0 ? 1 : -1);
    e->accept();
    return;
  }
  QAbstractScrollArea::wheelEvent(e);
}
void Canvas::focusInEvent(QFocusEvent* e) { QAbstractScrollArea::focusInEvent(e); viewport()->update(); }
void Canvas::focusOutEvent(QFocusEvent* e) { QAbstractScrollArea::focusOutEvent(e); viewport()->update(); }

// ---- Painting ----------------------------------------------------------------------------

// Topology draws arrows where walkers crossed from cell to cell and leaves the labels clear.
void Canvas::paintPaths(QPainter& q, int s, int ox, int oy, double dpr) {
  q.setRenderHint(QPainter::Antialiasing, true);
  if (view_ != View::Topology) {
    // Outside Topology the selected walker leaves fading outlines on its last cells, clear of
    // the labels.
    constexpr int kTail = 3;
    static constexpr int alpha[kTail] = {70, 40, 20};
    std::vector<Coordinate> drawn;
    const Walker* self = nullptr;
    if (state_.machine)
      for (const Walker& w : state_.machine->walkers)
        if (w.id == walker_) self = &w;
    if (self != nullptr) drawn.push_back({self->x, self->y});
    const double inset = std::max(2.5 * dpr, s * 0.04);
    q.setBrush(Qt::NoBrush);
    int steps = 0;
    for (auto it = path_.rbegin(); it != path_.rend() && steps < kTail; ++it) {
      if (it->walker != walker_ || it->from == it->to) continue;
      const int age = steps++;
      if (std::find(drawn.begin(), drawn.end(), it->from) != drawn.end()) continue;
      drawn.push_back(it->from);
      q.setPen(QPen(QColor(kInk.red(), kInk.green(), kInk.blue(), alpha[age]), std::max(1.0, 2 * dpr)));
      q.drawRoundedRect(QRectF(it->from.x * s - ox + 1 + inset, it->from.y * s - oy + 1 + inset, s - 1 - 2 * inset, s - 1 - 2 * inset), s * 0.07, s * 0.07);
    }
    q.setRenderHint(QPainter::Antialiasing, false);
    return;
  }
  // Each move is drawn once however often it was made, the selected walker's on top.
  using Move = std::array<int32_t, 4>;
  std::set<Move> moves[2];
  for (const PathStep& p : path_)
    if (p.from != p.to) moves[p.walker == walker_].insert({p.from.x, p.from.y, p.to.x, p.to.y});
  const Grid* grid = shownGrid();
  // The shortest way along one axis: a move that is shorter across the edge went across it.
  const bool wraps = program_ && program_->boundary == Boundary::Wrap;
  const auto shortest = [&](int d, int size) {
    if (!wraps || std::abs(d) <= 1) return d;
    const int over = d > 0 ? d - size : d + size;
    return std::abs(over) <= 1 || (std::abs(over) == 2 && std::abs(d) > 2) ? over : d;
  };
  for (int own = 0; own < 2; ++own) {
    const QColor ink = own ? kInk : QColor(128, 128, 136);
    const double weight = std::max(1.0, (own ? 2.0 : 1.25) * dpr), head = std::max(2.5 * dpr, s * (own ? 0.075 : 0.06));
    const QPen line(ink, weight, Qt::SolidLine, Qt::FlatCap);
    const auto arrow = [&](QPointF from, QPointF bend, QPointF to) {
      const double length = std::max(1e-6, std::hypot(to.x() - bend.x(), to.y() - bend.y()));
      const QPointF along = (to - bend) / length, across(-along.y(), along.x()), base = to - along * head * 1.5;
      QPainterPath curve(from);
      curve.quadTo(bend, base);
      q.setPen(line);
      q.setBrush(Qt::NoBrush);
      q.drawPath(curve);
      q.setPen(Qt::NoPen);
      q.setBrush(ink);
      q.drawPolygon(QPolygonF({to, base + across * head, base - across * head}));
    };
    for (const Move& m : moves[own]) {
      const QPointF a((m[0] + 0.5) * s - ox, (m[1] + 0.5) * s - oy), b((m[2] + 0.5) * s - ox, (m[3] + 0.5) * s - oy);
      const int rawX = m[2] - m[0], rawY = m[3] - m[1];
      const bool jump = grid->at(m[0], m[1]).opcode == static_cast<uint16_t>(Op::Jump);
      int dx = jump ? rawX : shortest(rawX, grid->width()), dy = jump ? rawY : shortest(rawY, grid->height());
      // A walker goes one cell, or two in a straight line. Anything else landed directly.
      if (std::max(std::abs(dx), std::abs(dy)) > 1 && (dx % 2 != 0 || dy % 2 != 0)) { dx = rawX; dy = rawY; }
      const bool seam = dx != rawX || dy != rawY;
      if (s < 14 * dpr) {  // no labels at this size, so plain lines read best
        q.setPen(line);
        if (!seam && std::abs(dx) <= 2 && std::abs(dy) <= 2) q.drawLine(a, b);
        continue;
      }
      const double length = std::hypot(dx, dy);
      const QPointF along(dx / length, dy / length), across(-along.y(), along.x());
      // Moves both ways between two cells pass side by side.
      const bool both = moves[0].count({m[2], m[3], m[0], m[1]}) != 0 || moves[1].count({m[2], m[3], m[0], m[1]}) != 0;
      const QPointF aside = both ? across * s * 0.09 : QPointF();
      if (!seam && !jump && std::abs(dx) <= 1 && std::abs(dy) <= 1) {
        const QPointF middle = (a + b) / 2 + aside;
        arrow(middle - along * s * 0.13, middle, middle + along * s * 0.13);
      } else if (!seam && !jump && std::abs(dx) <= 2 && std::abs(dy) <= 2) {
        // A skip bows round the label of the cell it passes over.
        const QPointF from = a + along * s * 0.38, to = b - along * s * 0.38, bend = (a + b) / 2 - across * s * 0.72;
        arrow(from, bend, to);
      } else {
        // Out through one edge and in through another: a bar for the edge of the grid, a ring for a jump.
        const QPointF edge = along * s * 0.5 / std::max(std::abs(along.x()), std::abs(along.y()));
        const auto mark = [&](QPointF at) {
          q.setPen(line);
          q.setBrush(Qt::white);
          if (seam) q.drawLine(at - across * s * 0.1, at + across * s * 0.1);
          else q.drawEllipse(at, s * 0.045, s * 0.045);
        };
        const QPointF out = a + edge + aside, in = b - edge + aside;
        arrow(out - along * s * 0.17, out - along * s * 0.1, out - along * s * 0.05);
        mark(out - along * s * 0.03);
        arrow(in + along * s * 0.03, in + along * s * 0.1, in + along * s * 0.16);
        mark(in + along * s * 0.03);
      }
    }
  }
  q.setBrush(Qt::NoBrush);
  q.setRenderHint(QPainter::Antialiasing, false);
}

void Canvas::paintEvent(QPaintEvent*) {
  QPainter q(viewport());
  // Everything below is in whole device pixels, so lines stay crisp at any scale factor.
  const double dpr = viewport()->devicePixelRatioF();
  q.scale(1 / dpr, 1 / dpr);
  const int W = static_cast<int>(std::ceil(viewport()->width() * dpr)), H = static_cast<int>(std::ceil(viewport()->height() * dpr));
  q.fillRect(0, 0, W, H, kBackdrop);
  const Grid* grid = shownGrid();
  const int s = std::max(4, static_cast<int>(std::lround(cell_ * dpr)));
  const QFont font = fixedFont();
  if (grid == nullptr) {
    QFont f = font;
    f.setPixelSize(static_cast<int>(14 * dpr));
    q.setFont(f);
    q.setPen(kSoft);
    q.drawText(QRect(0, 0, W, H), Qt::AlignCenter, tr("The source has errors. See the Source panel."));
    return;
  }
  const QPoint corner = origin();
  const int ox = -static_cast<int>(std::lround(corner.x() * dpr)), oy = -static_cast<int>(std::lround(corner.y() * dpr));
  const int x0 = std::max(0, ox / s), y0 = std::max(0, oy / s), x1 = std::min(grid->width() - 1, (ox + W) / s), y1 = std::min(grid->height() - 1, (oy + H) / s);
  const auto rect = [&](int x, int y) { return QRect(x * s - ox, y * s - oy, s, s); };
  const QRect sheet(x0 * s - ox, y0 * s - oy, (x1 - x0 + 1) * s + 1, (y1 - y0 + 1) * s + 1);
  // A grid that sits inside the view gets a soft shadow and its row and column numbers.
  const bool floating = corner.x() > 0 && corner.y() > 0;
  if (floating) {
    for (int i = 3; i >= 1; --i) {
      const int d = static_cast<int>(i * dpr);
      q.fillRect(sheet.adjusted(-d, -d + static_cast<int>(dpr), d, d + static_cast<int>(dpr)), QColor(20, 20, 40, 7));
    }
    const int margin = static_cast<int>(std::min(corner.x(), corner.y()) * dpr);
    if (margin >= 18 * dpr && s >= 24 * dpr) {
      QFont digits = font;
      digits.setPixelSize(static_cast<int>(10 * dpr));
      const int band = static_cast<int>(16 * dpr), gap = static_cast<int>(5 * dpr);
      const QRect chosen = selection();
      for (int x = x0; x <= x1; ++x) {
        const bool on = x >= chosen.left() && x <= chosen.right();
        digits.setWeight(on ? QFont::Bold : QFont::Normal);
        q.setFont(digits);
        q.setPen(on ? kAccent : kFaint);
        q.drawText(QRect(x * s - ox, sheet.top() - band - gap, s, band), Qt::AlignHCenter | Qt::AlignBottom, QString::number(x));
      }
      for (int y = y0; y <= y1; ++y) {
        const bool on = y >= chosen.top() && y <= chosen.bottom();
        digits.setWeight(on ? QFont::Bold : QFont::Normal);
        q.setFont(digits);
        q.setPen(on ? kAccent : kFaint);
        q.drawText(QRect(sheet.left() - band * 2 - gap, y * s - oy, band * 2, s), Qt::AlignRight | Qt::AlignVCenter, QString::number(y));
      }
    }
  }
  q.fillRect(sheet, Qt::white);

  const Walker* chosen = nullptr;
  if (state_.machine)
    for (const Walker& w : state_.machine->walkers)
      if (w.id == walker_) chosen = &w;

  const auto background = [&](const Cell& c) {
    if (c.colour == kBlack) return kInk;  // obstacles read the same in every view
    return view_ == View::Colour && c.colour != kGrey ? paletteColour(c.colour) : QColor(Qt::white);
  };
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x) {
      const QColor back = background(grid->at(x, y));
      if (back != QColor(Qt::white)) q.fillRect(rect(x, y), back);
    }
  if (s >= 8) {
    for (int x = x0; x <= x1 + 1; ++x) q.fillRect(x * s - ox, sheet.top(), 1, sheet.height(), x == 0 || x == grid->width() ? kEdge : kRule);
    for (int y = y0; y <= y1 + 1; ++y) q.fillRect(sheet.left(), y * s - oy, sheet.width(), 1, y == 0 || y == grid->height() ? kEdge : kRule);
  }

  if (view_ == View::Topology || trails_) paintPaths(q, s, ox, oy, dpr);  // under the labels

  // One size for every name and one for every argument, so the grid reads as a table.
  const bool readable = s >= 14 * dpr, roomy = s >= 36 * dpr;
  const auto size = [&](double share, int low, int high) {
    return std::clamp(static_cast<int>(std::lround(s * share)), static_cast<int>(low * dpr), static_cast<int>(high * dpr));
  };
  QFont name = font, body = font, glyph = font, number = font, small = font;
  name.setWeight(QFont::DemiBold);
  name.setPixelSize(size(0.19, 9, 24));
  body.setPixelSize(size(0.135, 8, 17));
  glyph.setPixelSize(size(0.30, 7, 30));
  number.setPixelSize(size(0.17, 8, 20));
  small.setPixelSize(size(0.115, 7, 12));
  QFont badge = small;
  badge.setWeight(QFont::DemiBold);
  const int least = static_cast<int>(6 * dpr);
  const auto shrunk = [&](QFont f, const QString& t, int width) {
    while (f.pixelSize() > least && QFontMetrics(f).horizontalAdvance(t) > width) f.setPixelSize(f.pixelSize() - 1);
    return f;
  };
  const qsizetype bodyLines = s >= 56 * dpr ? 3 : s >= 36 * dpr ? 2 : s >= 24 * dpr ? 1 : 0;
  const bool topology = view_ == View::Topology;  // names only, so the arrows between cells stay clear
  std::set<std::pair<int, int>> walked;
  if (topology)
    for (const PathStep& p : path_) { walked.insert({p.from.x, p.from.y}); walked.insert({p.to.x, p.to.y}); }
  const bool code = view_ != View::Harmony && view_ != View::Memory && view_ != View::Activity;

  // A cell with a walker badge keeps its top clear: one line fewer of arguments.
  std::set<std::pair<int, int>> badged;
  if (state_.machine && roomy)
    for (const Walker& w : state_.machine->walkers)
      if (w.status == Status::Active || w.id == walker_) badged.insert({w.x, w.y});

  q.setRenderHint(QPainter::Antialiasing, true);
  for (int y = y0; readable && y <= y1; ++y)
    for (int x = x0; x <= x1; ++x) {
      const Cell& c = grid->at(x, y);
      if (c.colour == kBlack) continue;
      const QRect r = rect(x, y);
      const bool dark = isDark(background(c));
      const bool tinted = view_ == View::Colour && c.colour != kGrey && c.colour != kWhite;
      const QColor strong = dark ? QColor(Qt::white) : kInk, quiet = dark ? QColor(240, 240, 245) : tinted ? QColor(28, 28, 30, 200) : kSoft, dim = dark ? QColor(255, 255, 255, 150) : tinted ? QColor(28, 28, 30, 110) : kFaint;
      const bool passed = !topology || walked.empty() || walked.count({x, y}) != 0;  // others are lighter in weight and tone
      const int margin = topology ? s * 19 / 100 : s / 10;
      const QRect inner = r.adjusted(margin, 0, -margin, 0);
      if (!code) {
        QString text;
        bool muted = false;
        if (view_ == View::Harmony) {
          text = QStringLiteral("%1,%2").arg(x - program_->originX).arg(program_->originY - y);
        } else if (view_ == View::Memory) {
          text = QString::number(c.value);
          muted = c.value == 0;
        } else if (chosen != nullptr) {
          const auto it = chosen->visits.find(grid->index(x, y));
          if (it != chosen->visits.end() && it->second != 0) text = QString::number(it->second);
        }
        if (!text.isEmpty()) {
          q.setFont(shrunk(number, text, inner.width()));
          q.setPen(muted ? dim : strong);
          q.drawText(inner, Qt::AlignCenter, text);
        }
      } else if (c.opcode == 0) {
        const double radius = std::max(dpr, s * 0.028);
        q.setPen(Qt::NoPen);
        q.setBrush(dim);
        q.drawEllipse(QPointF(r.left() + s / 2.0, r.top() + s / 2.0), radius, radius);
      } else if (c.opcode >= static_cast<uint16_t>(Op::East) && c.opcode <= static_cast<uint16_t>(Op::NorthEast)) {
        // Direction changes are drawn as arrows.
        const double half = std::max(3.0 * dpr, s * 0.14), barb = half * 0.62;
        q.save();
        q.translate(r.left() + s / 2.0, r.top() + s / 2.0);
        q.rotate(45.0 * (c.opcode - static_cast<uint16_t>(Op::East)));
        q.setPen(QPen(passed ? strong : kFaint, std::max(1.0, s * (passed ? 0.028 : 0.014)), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        q.setBrush(Qt::NoBrush);
        q.drawLine(QPointF(-half, 0), QPointF(half, 0));
        q.drawPolyline(QPolygonF({{half - barb, -barb}, {half, 0}, {half - barb, barb}}));
        q.restore();
      } else {
        // The name stands above its arguments, which lose their outer brackets.
        const QString text = spelling(c, x, y);
        if (topology) {
          const qsizetype end = text.indexOf(QLatin1Char('('));
          const QString title = text.startsWith(QLatin1Char('{')) ? QStringLiteral("{}") : end > 0 ? text.left(end) : text;
          QFont tf = title.size() <= 2 ? glyph : name;
          if (!passed) tf.setWeight(QFont::Normal);
          q.setFont(shrunk(tf, title, inner.width()));
          q.setPen(passed ? strong : kSoft);
          q.drawText(inner, Qt::AlignCenter, title);
          continue;
        }
        const qsizetype bracket = text.indexOf(QLatin1Char('('));
        const bool braced = text.startsWith(QLatin1Char('{'));
        QString head = braced ? QString() : bracket > 0 ? text.left(bracket) : text;
        const QString tail = braced ? text : bracket > 0 ? text.mid(bracket + 1, text.size() - bracket - 2) : QString();
        if (tail.isEmpty()) {
          q.setFont(shrunk(head.size() <= 2 ? glyph : name, head, inner.width()));
          q.setPen(strong);
          q.drawText(inner, Qt::AlignCenter, head);
        } else {
          QFont bf = body;
          QStringList lines;
          const int smallest = std::max(least, body.pixelSize() * 4 / 5);  // then cut short; hovering shows the rest
          const qsizetype room = bodyLines == 3 && badged.count({x, y}) != 0 ? 2 : bodyLines;
          for (; room > 0; bf.setPixelSize(bf.pixelSize() - 1)) {
            const auto columns = std::max<qsizetype>(2, static_cast<qsizetype>(inner.width() / QFontMetricsF(bf).horizontalAdvance(QLatin1Char('0'))));
            lines = wrapCall(tail, columns);
            const bool whole = std::all_of(lines.begin(), lines.end() - 1, [](const QString& l) { return kSeparators.contains(l.back()); });
            if (lines.size() <= room && whole) break;
            if (bf.pixelSize() > smallest) continue;
            if (lines.size() > room) {
              lines = lines.mid(0, room);
              lines.last() = lines.last().left(std::max<qsizetype>(1, columns - 1)) + QChar(0x2026);
            }
            break;
          }
          if (bodyLines == 0 && !head.isEmpty()) head += QChar(0x2026);  // it has arguments
          if (bodyLines == 0 && head.isEmpty()) head = QStringLiteral("{}");
          const QFont hf = shrunk(name, head, inner.width());
          const QFontMetrics hm(hf), bm(bf);
          const int headHeight = head.isEmpty() ? 0 : hm.height(), step = bm.lineSpacing();
          int top = r.top() + (s - headHeight - static_cast<int>(lines.size()) * step) / 2;
          if (!head.isEmpty()) {
            q.setFont(hf);
            q.setPen(strong);
            q.drawText(QRect(inner.left(), top, inner.width(), headHeight), Qt::AlignCenter, head);
            top += headHeight;
          }
          q.setFont(bf);
          q.setPen(head.isEmpty() ? strong : quiet);
          for (const QString& l : lines) {
            q.drawText(QRect(inner.left(), top, inner.width(), step), Qt::AlignCenter, l);
            top += step;
          }
        }
      }
      if (roomy && !topology && c.colour != kGrey) {  // the colour is always written as well
        q.setFont(small);
        const QFontMetrics sm(small);
        int left = r.left() + s / 14;
        const int topEdge = r.top() + s / 18;
        if (view_ != View::Colour && c.colour != kWhite) {
          const int side = sm.ascent() - static_cast<int>(dpr);
          q.setPen(Qt::NoPen);
          q.setBrush(paletteColour(c.colour));
          q.drawRoundedRect(QRectF(left, topEdge + (sm.height() - side) / 2.0, side, side), side * 0.25, side * 0.25);
          left += side + static_cast<int>(3 * dpr);
        }
        const QString tag = c.colour == kWhite ? QStringLiteral("W") : QStringLiteral("%1.%2").arg(hueOf(c.colour)).arg(lightOf(c.colour));
        q.setPen(dark ? QColor(255, 255, 255, 215) : quiet);
        q.drawText(QRect(left, topEdge, s, sm.height()), Qt::AlignLeft | Qt::AlignVCenter, tag);
      }
    }

  q.setBrush(Qt::NoBrush);
  if (state_.machine)
    for (const Edit& e : state_.machine->edits) {  // queued but not yet in effect
      q.setPen(QPen(QColor(180, 83, 9), std::max(1.0, 1.5 * dpr), Qt::DashLine));
      q.drawRoundedRect(QRectF(rect(e.x, e.y)).adjusted(3 * dpr, 3 * dpr, -2 * dpr, -2 * dpr), s * 0.06, s * 0.06);
    }
  for (const auto& [x, y] : breakpoints_) {
    const QRect r = rect(x, y);
    const double d = std::max(5.0, s / 5.5), gap = std::max(2.0, s / 16.0);
    const QRectF mark(r.right() - d - gap, r.bottom() - d - gap, d, d);
    q.setPen(Qt::NoPen);
    q.setBrush(kAlert);
    q.drawEllipse(mark);
    if (roomy) {
      q.setFont(badge);
      q.setPen(Qt::white);
      q.drawText(mark, Qt::AlignCenter, QStringLiteral("B"));
    }
  }

  // Walkers: an outline round the cell and a badge with the ID and heading. Several on one
  // cell share the outline and line their badges up.
  if (state_.machine) {
    std::map<std::pair<int, int>, std::vector<const Walker*>> places;
    for (const Walker& w : state_.machine->walkers)
      if (w.status == Status::Active || w.id == walker_)
        if (w.x >= x0 && w.x <= x1 && w.y >= y0 && w.y <= y1) places[{w.x, w.y}].push_back(&w);
    for (auto& [at, here] : places) {
      std::stable_sort(here.begin(), here.end(), [this](const Walker* a, const Walker* b) { return a->id == walker_ && b->id != walker_; });
      const QRect r = rect(at.first, at.second);
      const bool mine = here.front()->id == walker_;
      const bool live = std::any_of(here.begin(), here.end(), [](const Walker* w) { return w->status == Status::Active; });
      const QColor ink = isDark(background(grid->at(at.first, at.second))) ? QColor(Qt::white) : kInk;
      const double inset = std::max(2.5 * dpr, s * 0.04);
      q.setBrush(Qt::NoBrush);
      q.setPen(QPen(mine ? ink : QColor(128, 128, 136), std::max(1.0, (mine ? 2.0 : 1.25) * dpr), live ? Qt::SolidLine : Qt::DashLine));
      if (!topology || !roomy) q.drawRoundedRect(QRectF(r.left() + 1 + inset, r.top() + 1 + inset, s - 1 - 2 * inset, s - 1 - 2 * inset), s * 0.07, s * 0.07);
      const auto pointer = [&](QPointF where, double length, int dir, const QColor& fill) {
        q.save();
        q.translate(where);
        q.rotate(45.0 * dir);
        q.setBrush(fill);
        q.drawPolygon(QPolygonF({{length, 0}, {-length * 0.7, -length * 0.8}, {-length * 0.7, length * 0.8}}));
        q.restore();
      };
      if (!roomy) {
        q.setPen(QPen(ink, std::max(1.0, dpr)));
        pointer(QPointF(r.left() + s / 2.0, r.top() + s / 2.0), s * 0.2, here.front()->dir, mine ? ink : QColor(Qt::white));
        continue;
      }
      q.setFont(badge);
      const QFontMetricsF pm(badge);
      const double height = pm.height() + 2 * dpr, arrow = height * 0.3;
      const double top = r.top() + 1 + inset + 3 * dpr;
      double right = r.right() - inset - 3 * dpr;
      const size_t shown = std::min<size_t>(here.size(), 3);
      for (size_t i = 0; i < shown; ++i) {
        const Walker& w = *here[i];
        // The name if the cell has room for it beside the others, otherwise the number.
        QString label = walkerName(w.id);
        if (label.isEmpty() || view_ == View::State || pm.horizontalAdvance(label) + height * 1.7 > (right - r.left()) * (shown == 1 ? 0.9 : 0.45)) label = QString::number(w.id);
        if (view_ == View::State) label += w.status != Status::Active ? QStringLiteral(" end") : w.block != Block::None ? QStringLiteral(" ") + QString::fromUtf8(blockName(w.block).data(), static_cast<qsizetype>(blockName(w.block).size())) : QString();
        if (topology && w.status != Status::Active) label += QStringLiteral(" end");
        const double width = pm.horizontalAdvance(label) + 2 * arrow + height * 1.1;
        const QRectF pill(right - width, top, width, height);
        const bool own = w.id == walker_, active = w.status == Status::Active;
        const QColor fill = !active ? QColor(206, 206, 212) : own ? kInk : QColor(Qt::white);
        const QColor fore = active && own ? QColor(Qt::white) : kInk;
        q.setPen(QPen(ink == kInk ? (active ? kInk : QColor(150, 150, 158)) : QColor(Qt::white), std::max(1.0, dpr)));
        q.setBrush(fill);
        q.drawRoundedRect(pill, height / 2, height / 2);
        q.setPen(Qt::NoPen);
        const double tip = pill.left() + height * 0.45 + arrow;
        pointer(QPointF(tip, pill.center().y()), arrow, w.dir, fore);
        q.setPen(fore);
        q.drawText(QRectF(tip + arrow, pill.top(), pill.right() - tip - arrow - height * 0.3, height), Qt::AlignCenter, label);
        right = pill.left() - 2 * dpr;
      }
      if (here.size() > shown) {
        q.setPen(ink);
        q.drawText(QRectF(r.left(), top, right - r.left() - 2 * dpr, height), Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("+%1").arg(here.size() - shown));
      }
      if (view_ == View::Harmony && chosen != nullptr && at.first == chosen->x && at.second == chosen->y) {
        const bool absolute = chosen->mode == Mode::Absolute;
        const int64_t f = absolute ? chosen->x - state_.program->originX + chosen->u : chosen->u;
        const int64_t o = absolute ? state_.program->originY - chosen->y + chosen->z : chosen->z;
        q.setPen(kInk);
        q.drawText(QRectF(r).adjusted(inset + 4 * dpr, 0, 0, -inset - 2 * dpr), Qt::AlignLeft | Qt::AlignBottom, QStringLiteral("F%1 O%2").arg(f).arg(o));
      }
    }
  }
  q.setRenderHint(QPainter::Antialiasing, false);

  // Selection: a coloured outline with a white inner line, so it shows on any cell colour.
  const QRect chosenCells = selection();
  const QRect area(rect(chosenCells.left(), chosenCells.top()).topLeft(), QSize(chosenCells.width() * s + 1, chosenCells.height() * s + 1));
  const bool several = chosenCells.width() * chosenCells.height() > 1;
  const QColor mark = hasFocus() ? kAccent : QColor(138, 148, 170);
  const int weight = std::max(1, static_cast<int>(2 * dpr));
  const auto frame = [&](QRect r, int t, const QColor& colour) {
    q.fillRect(r.left(), r.top(), r.width(), t, colour);
    q.fillRect(r.left(), r.bottom() - t + 1, r.width(), t, colour);
    q.fillRect(r.left(), r.top(), t, r.height(), colour);
    q.fillRect(r.right() - t + 1, r.top(), t, r.height(), colour);
  };
  q.fillRect(area, QColor(kAccent.red(), kAccent.green(), kAccent.blue(), several ? 20 : 12));
  frame(area, weight, mark);
  frame(area.adjusted(weight, weight, -weight, -weight), std::max(1, weight / 2), Qt::white);
  if (several) frame(rect(cursor_.x(), cursor_.y()).adjusted(2 * weight, 2 * weight, -2 * weight + 1, -2 * weight + 1), std::max(1, weight / 2), mark);
}

}  // namespace helix::editor
