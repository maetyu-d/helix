#pragma once
class QFrame;
class QTextDocument;

namespace helix::editor {

void applyTheme();                         // one light look on every platform, safe to call again
QFrame* rule(bool vertical);               // a hairline between regions
void highlightSource(QTextDocument* doc);  // comments, declarations and strings

}  // namespace helix::editor
