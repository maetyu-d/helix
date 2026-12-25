#pragma once
#include <QCompleter>

#include "helix/program.hpp"

class QStandardItemModel;

namespace helix::editor {

// Completes the word being typed at the end of an instruction field: instructions at the start,
// expression names and the document's own names inside brackets.
class Completer : public QCompleter {
  Q_OBJECT
 public:
  explicit Completer(QObject* parent = nullptr);
  void use(const Program& program);
  QStringList splitPath(const QString& typed) const override;
  QString pathFromIndex(const QModelIndex& index) const override;

 private:
  QStandardItemModel* model_;
  QStringList own_;
};

}  // namespace helix::editor
