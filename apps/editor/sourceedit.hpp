#pragma once
#include <QPlainTextEdit>
#include <set>

namespace helix::editor {

// The source text with line numbers down the left. Lines with errors get a marked number.
class SourceEdit : public QPlainTextEdit {
 public:
  explicit SourceEdit(QWidget* parent = nullptr);
  int gutterWidth() const;
  void setErrorLines(std::set<int> lines);  // counted from 1
  const std::set<int>& errorLines() const { return errors_; }
  void paintGutter(QPaintEvent* e);

 protected:
  void resizeEvent(QResizeEvent* e) override;

 private:
  QWidget* gutter_;
  std::set<int> errors_;
};

}  // namespace helix::editor
