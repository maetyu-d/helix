#pragma once
#include <QString>
#include <vector>

namespace helix::editor {

struct ReferenceEntry {
  QString usage;    // with named arguments, for example COPY(x,y,w,h,X,Y)
  QString insert;   // what choosing the entry types
  QString meaning;
  bool instruction = true;  // otherwise a name or function for use inside expressions
};
// Every opcode from the checked-in table, then the expression names.
const std::vector<ReferenceEntry>& reference();
// One line about what is being typed: the usage and meaning of its instruction.
QString explain(const QString& typed);

}  // namespace helix::editor
