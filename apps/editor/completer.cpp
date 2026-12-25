#include "completer.hpp"

#include <QStandardItemModel>

#include "reference.hpp"

namespace helix::editor {
namespace {

constexpr int kKey = Qt::UserRole + 1;  // "i:" or "e:" and the word, so one list serves both places

qsizetype wordStart(const QString& typed) {
  qsizetype at = typed.size();
  while (at > 0 && (typed[at - 1].isLetterOrNumber() || typed[at - 1] == QLatin1Char('_'))) --at;
  return at;
}

QStandardItem* item(const QString& word, bool instruction) {
  auto* i = new QStandardItem(word);
  i->setData((instruction ? QStringLiteral("i:") : QStringLiteral("e:")) + word, kKey);
  return i;
}

}  // namespace

Completer::Completer(QObject* parent) : QCompleter(parent), model_(new QStandardItemModel(this)) {
  setModel(model_);
  setCompletionRole(kKey);
  setCaseSensitivity(Qt::CaseInsensitive);
}

void Completer::use(const Program& p) {
  QStringList own;
  for (const auto& l : p.lets) own << QString::fromStdString(l.name) + (l.params.empty() ? QString() : QStringLiteral("("));
  for (const auto& n : p.paramNames) own << QString::fromStdString(n);
  for (const auto& i : p.instruments) own << QString::fromStdString(i.alias);
  for (const auto& b : p.barriers) own << QString::fromStdString(b.name);
  if (own == own_ && model_->rowCount() != 0) return;
  own_ = own;
  // Short built-in names are quicker to type than to choose.
  for (const ReferenceEntry& e : reference())
    if (!e.instruction && e.insert.size() > 2) own << e.insert;
  own.removeDuplicates();
  own.sort(Qt::CaseInsensitive);
  QStringList instructions;
  for (const ReferenceEntry& e : reference())
    if (e.instruction && e.usage.size() > 1 && e.insert.size() > 1) instructions << e.insert;
  instructions.sort();
  model_->clear();
  for (const QString& w : instructions) model_->appendRow(item(w, true));
  for (const QString& w : own) model_->appendRow(item(w, false));
}

QStringList Completer::splitPath(const QString& typed) const {
  const qsizetype at = wordStart(typed);
  const QString word = typed.mid(at);
  if (word.isEmpty() || word[0].isDigit()) return {QStringLiteral("-")};  // matches nothing
  return {(at == 0 ? QStringLiteral("i:") : QStringLiteral("e:")) + word};
}

// The popup changes the field as its selection moves, so the start comes from the typed prefix.
QString Completer::pathFromIndex(const QModelIndex& index) const {
  const QString typed = completionPrefix();
  return typed.left(wordStart(typed)) + index.data(Qt::DisplayRole).toString();
}

}  // namespace helix::editor
