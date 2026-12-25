#include "sourceedit.hpp"

#include <QPainter>
#include <QTextBlock>
#include <algorithm>

namespace helix::editor {
namespace {

class Gutter : public QWidget {
 public:
  explicit Gutter(SourceEdit* edit) : QWidget(edit), edit_(edit) {}

 protected:
  void paintEvent(QPaintEvent* e) override { edit_->paintGutter(e); }

 private:
  SourceEdit* edit_;
};

}  // namespace

SourceEdit::SourceEdit(QWidget* parent) : QPlainTextEdit(parent), gutter_(new Gutter(this)) {
  const auto margins = [this] { setViewportMargins(gutterWidth(), 0, 0, 0); };
  connect(this, &QPlainTextEdit::blockCountChanged, this, margins);
  connect(this, &QPlainTextEdit::updateRequest, this, [this](const QRect& area, int dy) {
    if (dy != 0) gutter_->scroll(0, dy);
    else gutter_->update(0, area.y(), gutter_->width(), area.height());
  });
  margins();
}

int SourceEdit::gutterWidth() const {
  int digits = 2;
  for (int n = blockCount(); n >= 100; n /= 10) ++digits;
  return fontMetrics().horizontalAdvance(QLatin1Char('9')) * digits + 14;
}

void SourceEdit::setErrorLines(std::set<int> lines) {
  errors_ = std::move(lines);
  gutter_->update();
}

void SourceEdit::resizeEvent(QResizeEvent* e) {
  QPlainTextEdit::resizeEvent(e);
  const QRect inside = contentsRect();
  gutter_->setGeometry(inside.left(), inside.top(), gutterWidth(), inside.height());
}

void SourceEdit::paintGutter(QPaintEvent* e) {
  QPainter q(gutter_);
  q.fillRect(e->rect(), QColor(250, 250, 251));
  q.fillRect(gutter_->width() - 1, e->rect().top(), 1, e->rect().height(), QColor(232, 232, 236));
  q.setFont(font());
  const int current = textCursor().blockNumber();
  for (QTextBlock block = firstVisibleBlock(); block.isValid(); block = block.next()) {
    const QRectF box = blockBoundingGeometry(block).translated(contentOffset());
    if (box.top() > e->rect().bottom()) break;
    if (!block.isVisible() || box.bottom() < e->rect().top()) continue;
    const int line = block.blockNumber() + 1;
    const QRect row(0, static_cast<int>(box.top()), gutter_->width() - 1, fontMetrics().height());
    const bool bad = errors_.count(line) != 0;
    if (bad) q.fillRect(row, QColor(217, 45, 32));  // the line itself is tinted too, and the message names it
    q.setPen(bad ? QColor(Qt::white) : block.blockNumber() == current && hasFocus() ? QColor(28, 28, 30) : QColor(160, 160, 168));
    q.drawText(row.adjusted(0, 0, -6, 0), Qt::AlignRight | Qt::AlignVCenter, QString::number(line));
  }
}

}  // namespace helix::editor
