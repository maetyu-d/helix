#include "theme.hpp"

#include <QApplication>
#include <QFrame>
#include <QIcon>
#include <QPainter>
#include <QPainterPath>
#include <QStyledItemDelegate>
#include <QPalette>
#include <QStyleFactory>
#include <QSyntaxHighlighter>

namespace helix::editor {
namespace {

const char* kSheet = R"(
QMainWindow, QDialog { background: #fafafb; }
QToolTip { color: #1c1c1e; background: #ffffff; border: 1px solid #d4d4da; padding: 3px 6px; }

QTabBar { background: transparent; qproperty-drawBase: 0; }
QTabBar::tab { height: 27px; padding: 7px 11px 0 11px; border: none; border-bottom: 2px solid transparent; color: #6b6b73; background: transparent; }
QTabBar::tab:hover { color: #1c1c1e; }
QTabBar::tab:selected { color: #1c1c1e; border-bottom-color: #2563eb; }
QTabBar::tab:selected:focus { border-bottom: 3px solid #2563eb; height: 26px; }
QTabWidget::pane { border: none; border-top: 1px solid #e2e2e6; background: #fafafb; }

QToolButton { padding: 4px 10px 4px 8px; border: 1px solid #d4d4da; border-radius: 6px; background: #ffffff; color: #1c1c1e; }
QToolButton:hover { background: #f1f1f4; }
QToolButton:pressed { background: #e4e4e9; }
QToolButton#play { background: #1c1c1e; border-color: #1c1c1e; color: #ffffff; font-weight: 600; }
QToolButton#play:hover { background: #3a3a3f; }
QToolButton#play:pressed { background: #55555c; }

QPushButton { padding: 5px 14px; border: 1px solid #d4d4da; border-radius: 6px; background: #ffffff; color: #1c1c1e; }
QPushButton:hover { background: #f1f1f4; }
QPushButton:pressed { background: #e4e4e9; }
QPushButton:focus { border-color: #2563eb; }
QPushButton:default { background: #2563eb; border-color: #2563eb; color: #ffffff; }
QPushButton:default:hover { background: #1d4fd0; }

QPlainTextEdit, QTableWidget { border: none; background: #ffffff; }
QTableWidget#guide, QTableWidget#walkers, QTableWidget#breakpoints { selection-background-color: #dce7fd; selection-color: #1c1c1e; }
QTableWidget#palette { background: #fafafb; }
QHeaderView::section { background: #fafafb; border: none; border-bottom: 1px solid #e2e2e6; padding: 4px 6px; color: #6b6b73; }
QLabel#errors { background: #fdecea; color: #8a1c13; border-top: 1px solid #f3c7c2; }
QLineEdit#search { border: none; border-bottom: 1px solid #e2e2e6; padding: 6px 8px; background: #ffffff; }

QStatusBar { background: #fafafb; border-top: 1px solid #e2e2e6; }
QStatusBar::item { border: none; }
QStatusBar QLabel { color: #55555c; padding: 1px 4px; }
QStatusBar QLabel#stateMark { padding: 0 0 0 8px; }
QStatusBar QLabel#transport { color: #1c1c1e; font-weight: 600; }

QScrollBar:vertical { width: 11px; background: transparent; margin: 0; }
QScrollBar:horizontal { height: 11px; background: transparent; margin: 0; }
QScrollBar::handle { background: #c6c6ce; border-radius: 3px; margin: 3px; }
QScrollBar::handle:hover { background: #a4a4ae; }
QScrollBar::handle:vertical { min-height: 28px; }
QScrollBar::handle:horizontal { min-width: 28px; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
)";

class Highlighter : public QSyntaxHighlighter {
 public:
  using QSyntaxHighlighter::QSyntaxHighlighter;

 protected:
  void highlightBlock(const QString& text) override {
    static const QStringList words = {"helix", "size", "origin", "root", "bpm", "ppqn", "seed", "boundary", "collision", "barrier",
                                      "walker", "let", "instrument", "grid", "freq", "gate", "out", "param", "length"};
    QTextCharFormat keyword, comment, string;
    keyword.setForeground(QColor(29, 78, 216));
    keyword.setFontWeight(QFont::DemiBold);
    comment.setForeground(QColor(138, 138, 147));
    comment.setFontItalic(true);
    string.setForeground(QColor(15, 118, 110));
    qsizetype first = 0;
    while (first < text.size() && text[first].isSpace()) ++first;
    qsizetype end = first;
    while (end < text.size() && text[end].isLetter()) ++end;
    if (words.contains(text.mid(first, end - first)) && (end == text.size() || text[end].isSpace()))
      setFormat(static_cast<int>(first), static_cast<int>(end - first), keyword);
    qsizetype quote = -1;
    for (qsizetype i = 0; i < text.size(); ++i) {
      const QChar c = text[i];
      if (quote >= 0) {
        if (c == QLatin1Char('\\')) ++i;
        else if (c == QLatin1Char('"')) {
          setFormat(static_cast<int>(quote), static_cast<int>(i - quote + 1), string);
          quote = -1;
        }
      } else if (c == QLatin1Char('"')) {
        quote = i;
      } else if (c == QLatin1Char('/') && i + 1 < text.size() && text[i + 1] == QLatin1Char('/')) {
        setFormat(static_cast<int>(i), static_cast<int>(text.size() - i), comment);
        break;
      }
    }
  }
};

}  // namespace

void applyTheme() {
  static bool done = false;
  if (done || qApp == nullptr) return;
  done = true;
  QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
  const QColor ink(28, 28, 30), panel(250, 250, 251), line(212, 212, 218), accent(37, 99, 235), off(160, 160, 168);
  QPalette p;
  p.setColor(QPalette::Window, panel);
  p.setColor(QPalette::WindowText, ink);
  p.setColor(QPalette::Base, Qt::white);
  p.setColor(QPalette::AlternateBase, QColor(245, 245, 247));
  p.setColor(QPalette::Text, ink);
  p.setColor(QPalette::Button, Qt::white);
  p.setColor(QPalette::ButtonText, ink);
  p.setColor(QPalette::BrightText, Qt::white);
  p.setColor(QPalette::Highlight, accent);
  p.setColor(QPalette::HighlightedText, Qt::white);
  p.setColor(QPalette::PlaceholderText, off);
  p.setColor(QPalette::ToolTipBase, Qt::white);
  p.setColor(QPalette::ToolTipText, ink);
  p.setColor(QPalette::Light, Qt::white);
  p.setColor(QPalette::Midlight, QColor(238, 238, 242));
  p.setColor(QPalette::Mid, line);
  p.setColor(QPalette::Dark, QColor(176, 176, 184));
  p.setColor(QPalette::Shadow, QColor(120, 120, 128));
  for (const auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) p.setColor(QPalette::Disabled, role, off);
  QApplication::setPalette(p);
  qApp->setStyleSheet(QString::fromLatin1(kSheet));
}

QFrame* rule(bool vertical) {
  auto* f = new QFrame;
  f->setFrameShape(QFrame::NoFrame);
  vertical ? f->setFixedWidth(1) : f->setFixedHeight(1);
  f->setStyleSheet(QStringLiteral("background: #e2e2e6;"));
  return f;
}

void highlightSource(QTextDocument* doc) { new Highlighter(doc); }

QIcon glyph(Glyph shape, const QColor& colour, int size) {
  QIcon icon;
  for (const int scale : {1, 2, 3}) {
    QPixmap pixels((size + size / 3) * scale, size * scale);  // a gap on the right, before the label
    pixels.fill(Qt::transparent);
    QPainter q(&pixels);
    q.setRenderHint(QPainter::Antialiasing);
    q.scale(size * scale / 12.0, size * scale / 12.0);  // drawn on a 12 by 12 field
    q.setPen(Qt::NoPen);
    q.setBrush(colour);
    const QPen line(colour, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    switch (shape) {
      case Glyph::Play: q.drawPolygon(QPolygonF({{3, 1.5}, {10.5, 6}, {3, 10.5}})); break;
      case Glyph::Pause:
        q.drawRoundedRect(QRectF(2.5, 2, 2.6, 8), 0.6, 0.6);
        q.drawRoundedRect(QRectF(6.9, 2, 2.6, 8), 0.6, 0.6);
        break;
      case Glyph::Step:
        q.drawPolygon(QPolygonF({{1.5, 2}, {7.5, 6}, {1.5, 10}}));
        q.drawRoundedRect(QRectF(8.4, 2, 2.2, 8), 0.6, 0.6);
        break;
      case Glyph::Reset: {
        q.setBrush(Qt::NoBrush);
        q.setPen(line);
        q.drawArc(QRectF(2, 2.2, 8, 8), 60 * 16, 290 * 16);
        q.setPen(Qt::NoPen);
        q.setBrush(colour);
        q.drawPolygon(QPolygonF({{5.2, 0.2}, {9.2, 2.4}, {5.6, 4.8}}));
        break;
      }
      case Glyph::Linked: q.drawEllipse(QPointF(6, 6), 3.6, 3.6); break;
      case Glyph::Unlinked:
      case Glyph::Stopped:
        q.setBrush(Qt::NoBrush);
        q.setPen(line);
        shape == Glyph::Stopped ? q.drawRoundedRect(QRectF(2.6, 2.6, 6.8, 6.8), 1, 1) : q.drawEllipse(QPointF(6, 6), 3.4, 3.4);
        break;
      case Glyph::Alert: q.drawPolygon(QPolygonF({{6, 1}, {11, 6}, {6, 11}, {1, 6}})); break;
    }
    q.end();
    pixels.setDevicePixelRatio(scale);
    icon.addPixmap(pixels);
  }
  return icon;
}

namespace {
class Swatch : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;
  void paint(QPainter* q, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
    q->save();
    q->setRenderHint(QPainter::Antialiasing);
    const QRectF box = QRectF(option.rect).adjusted(1.5, 1.5, -1.5, -1.5);
    const QColor back = index.data(Qt::BackgroundRole).value<QBrush>().color();
    const bool chosen = option.state & QStyle::State_Selected, light = qGray(back.rgb()) > 225;
    q->setPen(chosen ? QPen(QColor(28, 28, 30), 2) : light ? QPen(QColor(212, 212, 218), 1) : QPen(Qt::NoPen));
    q->setBrush(back);
    q->drawRoundedRect(chosen ? box.adjusted(0.5, 0.5, -0.5, -0.5) : box, 4, 4);
    QFont f = option.font;
    f.setPixelSize(11);
    if (chosen) f.setWeight(QFont::DemiBold);
    q->setFont(f);
    q->setPen(index.data(Qt::ForegroundRole).value<QBrush>().color());
    q->drawText(box, Qt::AlignCenter, index.data(Qt::DisplayRole).toString());
    q->restore();
  }
};
}  // namespace

QAbstractItemDelegate* swatchDelegate(QObject* parent) { return new Swatch(parent); }

}  // namespace helix::editor
