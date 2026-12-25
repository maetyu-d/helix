#include "canvas.hpp"

#include <QFontDatabase>
#include <QFontInfo>
#include <QKeyEvent>
#include <QPainter>
#include <QScrollBar>
#include <algorithm>
#include <cmath>
#include <map>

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
  if (c == kBlack) return Qt::black;
  if (!isChromatic(c)) return QColor(232, 232, 232);
  static constexpr int hue[12] = {0, 14, 32, 54, 80, 120, 164, 186, 210, 236, 272, 312};
  static constexpr int saturation[3] = {255, 235, 110}, value[3] = {165, 255, 255};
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
  if (program_)
    for (int size : {48, 56, 64, 80, 96, 112})
      if (program_->width * size < viewport()->width() && program_->height * size < viewport()->height()) cell_ = size;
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

QPoint Canvas::cellAt(QPoint p) const {
  return {(p.x() + horizontalScrollBar()->value()) / cell_, (p.y() + verticalScrollBar()->value()) / cell_};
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
  if (e->button() == Qt::LeftButton) setCursorCell(cellAt(e->position().toPoint()), e->modifiers() & Qt::ShiftModifier);
}
void Canvas::mouseMoveEvent(QMouseEvent* e) {
  if (e->buttons() & Qt::LeftButton) setCursorCell(cellAt(e->position().toPoint()), true);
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

// A move across a seam or a jump is drawn as two stubs with end marks.
void Canvas::paintPaths(QPainter& q, int s, int ox, int oy, double dpr) {
  const bool topology = view_ == View::Topology;
  q.setRenderHint(QPainter::Antialiasing, true);
  const size_t recent = topology ? path_.size() : std::min<size_t>(path_.size(), 64);
  const auto centre = [&](const Coordinate& c) { return QPointF((c.x + 0.5) * s - ox, (c.y + 0.5) * s - oy); };
  for (size_t i = path_.size() - recent; i < path_.size(); ++i) {
    const PathStep& p = path_[i];
    if (p.from == p.to) continue;
    const bool mine = p.walker == walker_;
    const int width = std::max(1, static_cast<int>((mine && topology ? 2 : 1) * dpr));
    // Outside Topology the trail is only a hint and must not strike through the labels.
    q.setPen(QPen(topology ? (mine ? QColor(0, 0, 0) : QColor(140, 140, 140)) : (mine ? QColor(165, 165, 165) : QColor(215, 215, 215)), width));
    const int dx = p.to.x - p.from.x, dy = p.to.y - p.from.y;
    const QPointF a = centre(p.from), b = centre(p.to);
    if (std::abs(dx) <= 2 && std::abs(dy) <= 2) {
      q.drawLine(a, b);
    } else {
      const double length = std::hypot(dx, dy), ux = -dx / length * s * 0.45, uy = -dy / length * s * 0.45;
      q.drawLine(a, a + QPointF(ux, uy));
      q.drawLine(b, b - QPointF(ux, uy));
      const double m = s * 0.07;
      q.drawRect(QRectF(a.x() + ux - m, a.y() + uy - m, 2 * m, 2 * m));
      q.drawRect(QRectF(b.x() - ux - m, b.y() - uy - m, 2 * m, 2 * m));
    }
  }
  q.setRenderHint(QPainter::Antialiasing, false);
}

void Canvas::paintEvent(QPaintEvent*) {
  QPainter q(viewport());
  // Everything below is in whole device pixels, so lines stay crisp at any scale factor.
  const double dpr = viewport()->devicePixelRatioF();
  q.scale(1 / dpr, 1 / dpr);
  const int W = static_cast<int>(std::ceil(viewport()->width() * dpr)), H = static_cast<int>(std::ceil(viewport()->height() * dpr));
  q.fillRect(0, 0, W, H, Qt::white);
  const Grid* grid = shownGrid();
  const int s = std::max(4, static_cast<int>(std::lround(cell_ * dpr)));
  QFont font = fixedFont();
  if (grid == nullptr) {
    font.setPixelSize(static_cast<int>(14 * dpr));
    q.setFont(font);
    q.drawText(QRect(0, 0, W, H), Qt::AlignCenter, tr("The source has errors. See the Source panel."));
    return;
  }
  const int ox = static_cast<int>(std::lround(horizontalScrollBar()->value() * dpr)), oy = static_cast<int>(std::lround(verticalScrollBar()->value() * dpr));
  const int x0 = ox / s, y0 = oy / s, x1 = std::min(grid->width() - 1, (ox + W) / s), y1 = std::min(grid->height() - 1, (oy + H) / s);
  const auto rect = [&](int x, int y) { return QRect(x * s - ox, y * s - oy, s, s); };

  const Walker* chosen = nullptr;
  if (state_.machine)
    for (const Walker& w : state_.machine->walkers)
      if (w.id == walker_) chosen = &w;

  const bool readable = s >= 14 * dpr, roomy = s >= 36 * dpr;
  QFont small = font;
  font.setPixelSize(std::clamp(static_cast<int>(s * 0.38), 6, static_cast<int>(22 * dpr)));
  small.setPixelSize(std::clamp(static_cast<int>(s * 0.22), 6, static_cast<int>(13 * dpr)));
  const QFontMetrics metrics(font);
  const QColor line(208, 208, 208);

  const auto background = [&](const Cell& c) {
    if (c.colour == kBlack) return QColor(Qt::black);  // obstacles read the same in every view
    return view_ == View::Colour && c.colour != kGrey ? paletteColour(c.colour) : QColor(Qt::white);
  };
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x) {
      const QColor back = background(grid->at(x, y));
      if (back != QColor(Qt::white)) q.fillRect(rect(x, y), back);
    }
  if (s >= 8) {
    for (int x = x0; x <= x1 + 1; ++x) q.fillRect(x * s - ox, 0, 1, std::min(H, (y1 + 1) * s - oy + 1), line);
    for (int y = y0; y <= y1 + 1; ++y) q.fillRect(0, y * s - oy, std::min(W, (x1 + 1) * s - ox + 1), 1, line);
  }

  if (view_ == View::Topology || trails_) paintPaths(q, s, ox, oy, dpr);  // under the labels

  for (int y = y0; readable && y <= y1; ++y)
    for (int x = x0; x <= x1; ++x) {
      const Cell& c = grid->at(x, y);
      const QRect r = rect(x, y);
      const bool filled = view_ == View::Colour && c.colour != kGrey;
      const QColor back = background(c);
      if (c.colour == kBlack) continue;
      QString text;
      switch (view_) {
        case View::Harmony: text = QStringLiteral("%1,%2").arg(x - program_->originX).arg(program_->originY - y); break;
        case View::Memory: text = QString::number(c.value); break;
        case View::Activity: {
          uint32_t n = 0;
          if (chosen != nullptr) {
            const auto it = chosen->visits.find(grid->index(x, y));
            if (it != chosen->visits.end()) n = it->second;
          }
          text = n == 0 ? QString() : QString::number(n);
          break;
        }
        default: text = spelling(c, x, y); break;
      }
      const QRect inner = r.adjusted(s / 12, 0, -s / 12, 0);
      const bool muted = (view_ == View::Memory && c.value == 0) || (c.opcode == 0 && view_ != View::Harmony && view_ != View::Memory && view_ != View::Activity);
      q.setFont(font);
      if (!text.isEmpty()) {
        const bool tight = metrics.horizontalAdvance(text) > inner.width();
        const qsizetype bracket = text.indexOf(QLatin1Char('('));
        if (tight && roomy && bracket > 0) {
          // A call too long for one line is split at its bracket. Arguments stay on one line if
          // they can, and otherwise wrap over up to three.
          const QString head = text.left(bracket), arguments = text.mid(bracket);
          QFont split = font;
          const int least = std::max(static_cast<int>(8 * dpr), static_cast<int>(s * 0.10));
          const auto lay = [&](int from, int to, qsizetype limit) {
            QStringList lines;
            for (int size = std::max(from, to); size >= to; --size) {
              split.setPixelSize(size);
              const auto columns = std::max<qsizetype>(2, static_cast<qsizetype>(inner.width() / QFontMetricsF(split).horizontalAdvance(QLatin1Char('0'))));
              lines = wrapCall(arguments, columns);
              const bool whole = std::all_of(lines.begin(), lines.end() - 1, [](const QString& l) { return kSeparators.contains(l.back()); });
              if (head.size() <= columns && lines.size() <= limit && whole) return lines;
              if (size > to) continue;
              if (lines.size() > limit) {
                lines = lines.mid(0, limit);
                lines.last() = lines.last().left(columns - 1) + QChar(0x2026);
              }
            }
            return lines;
          };
          QStringList lines = lay(static_cast<int>(s * 0.28), std::max(least, static_cast<int>(s * 0.14)), 1);
          if (lines.last().endsWith(QChar(0x2026))) lines = lay(static_cast<int>(s * 0.17), least, 3);
          const QFontMetrics m(split);
          const QString shown = m.elidedText(head, Qt::ElideRight, inner.width()) + QLatin1Char('\n') + lines.join(QLatin1Char('\n'));
          if (filled && qGray(back.rgb()) < 110) q.fillRect(m.boundingRect(inner, Qt::AlignCenter, shown).intersected(r), Qt::white);
          q.setFont(split);
          q.setPen(Qt::black);
          q.drawText(inner, Qt::AlignCenter, shown);
          text.clear();
        }
      }
      if (!text.isEmpty()) {
        const bool tight = metrics.horizontalAdvance(text) > inner.width();
        const QFontMetrics used = tight ? QFontMetrics(small) : metrics;
        if (tight) q.setFont(small);
        const QString shown = used.elidedText(text, Qt::ElideRight, inner.width());
        const bool darkBack = filled && qGray(back.rgb()) < 110;
        if (darkBack && !muted) {
          const QRect tag = used.boundingRect(inner, Qt::AlignCenter, shown).adjusted(-s / 16, 0, s / 16, 0).intersected(r);
          q.fillRect(tag, Qt::white);
        }
        q.setPen(muted && !filled ? QColor(150, 150, 150) : QColor(Qt::black));
        q.drawText(inner, Qt::AlignCenter, shown);
      }
      if (roomy && c.colour != kGrey) {  // the colour is always written as well
        q.setFont(small);
        const QString tag = c.colour == kWhite ? QStringLiteral("W") : QStringLiteral("%1.%2").arg(hueOf(c.colour)).arg(lightOf(c.colour));
        const QRect at = QFontMetrics(small).boundingRect(r.adjusted(s / 16, s / 32, 0, 0), Qt::AlignLeft | Qt::AlignTop, tag);
        if (filled && qGray(back.rgb()) < 110) q.fillRect(at, Qt::white);
        q.setPen(Qt::black);
        q.drawText(r.adjusted(s / 16, s / 32, 0, 0), Qt::AlignLeft | Qt::AlignTop, tag);
      }
    }

  q.setBrush(Qt::NoBrush);
  if (state_.machine)
    for (const Edit& e : state_.machine->edits) {  // queued but not yet in effect
      q.setPen(QPen(Qt::black, std::max(1, static_cast<int>(dpr)), Qt::DashLine));
      q.drawRect(rect(e.x, e.y).adjusted(2, 2, -3, -3));
    }
  for (const auto& [x, y] : breakpoints_) {
    const QRect r = rect(x, y);
    const int m = std::max(4, s / 5);
    const QRect mark(r.right() - m, r.top() + 1, m, m);
    q.fillRect(mark, Qt::black);
    if (roomy) {
      q.setFont(small);
      q.setPen(Qt::white);
      q.drawText(mark, Qt::AlignCenter, QStringLiteral("B"));
    }
  }

  // Walkers. Several on one cell are fanned out and counted.
  if (state_.machine) {
    std::map<std::pair<int, int>, std::vector<const Walker*>> places;
    for (const Walker& w : state_.machine->walkers)
      if (w.status == Status::Active || w.id == walker_)
        if (w.x >= x0 && w.x <= x1 && w.y >= y0 && w.y <= y1) places[{w.x, w.y}].push_back(&w);
    q.setRenderHint(QPainter::Antialiasing, true);
    for (const auto& [at, here] : places) {
      const QRect r = rect(at.first, at.second);
      const size_t shown = std::min<size_t>(here.size(), 3);
      for (size_t i = 0; i < shown; ++i) {
        const Walker& w = *here[i];
        const double size = s * 0.17;
        const QPointF c(r.left() + s * (0.80 - 0.27 * static_cast<double>(i)), r.top() + s * 0.80);
        q.save();
        q.translate(c);
        q.rotate(45.0 * w.dir);
        const QPolygonF arrow({{size, 0}, {-size * 0.8, -size * 0.8}, {-size * 0.35, 0}, {-size * 0.8, size * 0.8}});
        q.setPen(QPen(Qt::black, std::max(1.0, dpr)));
        q.setBrush(w.status != Status::Active ? QBrush(QColor(190, 190, 190)) : w.id == walker_ ? QBrush(Qt::black) : QBrush(Qt::white));
        q.drawPolygon(arrow);
        q.restore();
        if (roomy) {
          q.setFont(small);
          QString label = QString::number(w.id);
          if (view_ == View::State) label += w.status != Status::Active ? QStringLiteral(" end") : w.block != Block::None ? QStringLiteral(" ") + QString::fromUtf8(blockName(w.block).data(), static_cast<qsizetype>(blockName(w.block).size())) : QString();
          const QRect box = QFontMetrics(small).boundingRect(label).adjusted(-2, 0, 2, 0);
          QRect place(static_cast<int>(c.x()) - box.width() / 2, r.top() + s / 16 + static_cast<int>(i) * box.height(), box.width(), box.height());
          if (place.right() > r.right()) place.moveRight(r.right() - 1);
          q.fillRect(place, Qt::white);
          q.setPen(Qt::black);
          q.drawText(place, Qt::AlignCenter, label);
        }
      }
      if (here.size() > shown && roomy) {
        q.setFont(small);
        q.setPen(Qt::black);
        q.drawText(r.adjusted(s / 16, 0, 0, -s / 16), Qt::AlignLeft | Qt::AlignBottom, QStringLiteral("+%1").arg(here.size() - shown));
      }
      if (view_ == View::Harmony && chosen != nullptr && roomy && at.first == chosen->x && at.second == chosen->y) {
        const bool absolute = chosen->mode == Mode::Absolute;
        const int64_t f = absolute ? chosen->x - state_.program->originX + chosen->u : chosen->u;
        const int64_t o = absolute ? state_.program->originY - chosen->y + chosen->z : chosen->z;
        q.setFont(small);
        const QString label = QStringLiteral("F%1 O%2").arg(f).arg(o);
        const QRect box = QFontMetrics(small).boundingRect(r.adjusted(s / 16, 0, 0, -s / 16), Qt::AlignLeft | Qt::AlignBottom, label);
        q.fillRect(box, Qt::white);
        q.setPen(Qt::black);
        q.drawText(box, Qt::AlignCenter, label);
      }
    }
    q.setRenderHint(QPainter::Antialiasing, false);
  }

  // Selection: a double outline, heavier when the grid has focus.
  const QRect chosenCells = selection();
  const QRect area(rect(chosenCells.left(), chosenCells.top()).topLeft(), QSize(chosenCells.width() * s + 1, chosenCells.height() * s + 1));
  const int weight = std::max(1, static_cast<int>((hasFocus() ? 2 : 1) * dpr));
  const auto frame = [&](QRect r, int t, const QColor& colour) {
    q.fillRect(r.left(), r.top(), r.width(), t, colour);
    q.fillRect(r.left(), r.bottom() - t + 1, r.width(), t, colour);
    q.fillRect(r.left(), r.top(), t, r.height(), colour);
    q.fillRect(r.right() - t + 1, r.top(), t, r.height(), colour);
  };
  frame(area, weight, Qt::black);
  frame(area.adjusted(weight, weight, -weight, -weight), std::max(1, weight / 2), Qt::white);
  if (chosenCells.width() * chosenCells.height() > 1) {
    const QRect r = rect(cursor_.x(), cursor_.y()).adjusted(3 * weight, 3 * weight, -3 * weight, -3 * weight);
    frame(r, std::max(1, weight / 2), Qt::black);
  }
}

}  // namespace helix::editor
