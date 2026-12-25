#pragma once
#include <QAbstractScrollArea>
#include <deque>
#include <set>

#include "engine.hpp"

class QPainter;

namespace helix::editor {

enum class View : uint8_t { Code, Colour, Harmony, Memory, Activity, Topology, State };
QString viewName(View v);
QFont fixedFont();
QColor paletteColour(uint8_t colour);
QStringList wrapCall(const QString& text, qsizetype columns);
QString colourName(uint8_t colour);  // spoken form, for example "yellow normal 3.1"

class Canvas : public QAbstractScrollArea {
  Q_OBJECT
 public:
  explicit Canvas(QWidget* parent = nullptr);

  void setProgram(ProgramPtr p);                 // the document's last good program
  void setState(const UiState& s, bool showRuntime);
  void addPath(const std::vector<PathStep>& steps);
  void clearPath() { path_.clear(); viewport()->update(); }
  void setBreakpoints(std::set<std::pair<int, int>> cells) { breakpoints_ = std::move(cells); viewport()->update(); }
  void setView(View v);
  View view() const { return view_; }
  void setTrails(bool on) { trails_ = on; viewport()->update(); }
  void setSelectedWalker(uint32_t id) { walker_ = id; viewport()->update(); }
  void zoom(int steps);
  void fit();  // larger cells when the whole grid still fits, never below the default
  int cellSize() const { return cell_; }
  void pan(int dx, int dy);
  void moveCursor(int dx, int dy, bool extend);
  void setCursorCell(QPoint cell, bool extend = false);
  QPoint cursorCell() const { return cursor_; }
  QRect selection() const { return QRect(anchor_, cursor_).normalized(); }
  void select(const QRect& r);
  const Grid* shownGrid() const;
  QString walkerName(uint32_t id) const;         // empty for a forked walker
  QPoint cellCentre(int x, int y) const;         // viewport pixel
  QString cellTip(int x, int y) const;           // rich text shown on hover, empty off the grid
  QString cellLabel(int x, int y) const;         // full instruction text of the shown grid
  const std::deque<PathStep>& path() const { return path_; }

 Q_SIGNALS:
  void cursorChanged();
  void viewChanged();
  void editRequested();
  void menuRequested(const QPoint& globalPosition);
  void brushRequested();  // Alt-press or Alt-drag reached the cursor cell

 protected:
  void paintEvent(QPaintEvent* e) override;
  void resizeEvent(QResizeEvent* e) override;
  void keyPressEvent(QKeyEvent* e) override;
  bool focusNextPrevChild(bool next) override;
  void mousePressEvent(QMouseEvent* e) override;
  void mouseMoveEvent(QMouseEvent* e) override;
  void mouseDoubleClickEvent(QMouseEvent* e) override;
  void wheelEvent(QWheelEvent* e) override;
  void focusInEvent(QFocusEvent* e) override;
  void focusOutEvent(QFocusEvent* e) override;
  bool viewportEvent(QEvent* e) override;
  void contextMenuEvent(QContextMenuEvent* e) override;

 private:
  void paintPaths(QPainter& q, int s, int ox, int oy, double dpr);
  void updateRange();
  QPoint origin() const;
  QPoint cellAt(QPoint pixel) const;
  void announce();
  const OperandTuple* tuple(const Cell& c) const;
  QString spelling(const Cell& c, int x, int y) const;  // prefers the document's own names

  ProgramPtr program_;
  UiState state_;
  bool runtime_ = false, trails_ = true;
  View view_ = View::Colour;
  int cell_ = 40;
  bool fitted_ = true;  // follow the window size until someone zooms
  QPoint anchor_{0, 0}, cursor_{0, 0};
  uint32_t walker_ = 1;
  std::deque<PathStep> path_;
  std::set<std::pair<int, int>> breakpoints_;
};

}  // namespace helix::editor
