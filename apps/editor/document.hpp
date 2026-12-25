#pragma once
#include <QObject>
#include <QRect>
#include <QTextDocument>
#include <QTimer>

#include "helix/program.hpp"

namespace helix::editor {

struct CellText { int x = 0, y = 0; std::string text; };

// Source text is the single model. Grid edits are text edits, so comments survive and one undo
// history covers both. The last program that compiled stays available while the text has errors.
class Document : public QObject {
  Q_OBJECT
 public:
  explicit Document(QTextDocument* text, QObject* parent = nullptr);

  void setSource(const QString& source, const QString& path);  // clears history
  QString source() const { return text_->toPlainText(); }
  QString path() const { return path_; }
  bool open(const QString& path, QString& error);
  bool save(const QString& path, QString& error);  // temporary sibling, then replace
  bool isModified() const { return text_->isModified(); }

  const ProgramPtr& program() const { return program_; }
  bool isCurrent();  // compiles pending text, true when it matches program()
  const std::vector<Diagnostic>& diagnostics() const { return diagnostics_; }

  // Grid editing. All of these refuse while the text has errors and report through message().
  bool setCells(const std::vector<CellText>& cells);
  std::string cellText(int x, int y) const;
  QString copy(const QRect& r) const;
  bool paste(QPoint at, const QString& text);
  bool rotate(const QRect& r, bool clockwise, QRect& result);

  static bool sameDeclarations(const Program& a, const Program& b);
  static std::vector<CellText> changedCells(const Program& from, const Program& to);

 Q_SIGNALS:
  void compiled(bool ok);
  void message(const QString& text);

 private:
  void compileNow();
  QTextDocument* text_;
  QTimer timer_;
  QString path_;
  bool crlf_ = false, stale_ = true, loading_ = false;
  ProgramPtr program_;
  bool good_ = false;
  std::vector<Diagnostic> diagnostics_;
};

}  // namespace helix::editor
