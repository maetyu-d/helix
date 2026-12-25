#pragma once
class QAbstractItemDelegate;
class QColor;
class QFrame;
class QIcon;
class QObject;
class QTextDocument;

namespace helix::editor {

void applyTheme();                         // one light look on every platform, safe to call again
QFrame* rule(bool vertical);               // a hairline between regions
void highlightSource(QTextDocument* doc);  // comments, declarations and strings

// Small drawn shapes for the transport buttons and the state mark in the status strip.
enum class Glyph { Play, Pause, Step, Reset, Linked, Unlinked, Stopped, Alert };
QIcon glyph(Glyph shape, const QColor& colour, int size = 12);
QAbstractItemDelegate* swatchDelegate(QObject* parent);  // palette cells as rounded swatches

}  // namespace helix::editor
