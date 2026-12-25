// Drives the real main window through key events. ctest runs it on the offscreen platform.
// HELIX_SHOTS=DIR also saves a picture of every view.
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QAbstractItemView>
#include <QCompleter>
#include <QTimer>
#include <QToolButton>
#include <QtTest/QTest>
#include <atomic>
#include <deque>
#include <iostream>

#include "../check.hpp"
#include "mainwindow.hpp"
#include "sourceedit.hpp"
#include <QTextBlock>
#include <QContextMenuEvent>
#include <QMimeData>
#include <QMenu>

using namespace helix;
using namespace helix::editor;

inline std::ostream& operator<<(std::ostream& o, const QString& s) { return o << s.toStdString(); }

namespace {

const QString kExamples = QStringLiteral(HELIX_SOURCE_DIR "/examples/");

struct Rig {
  MainWindow w;
  int asked = 0;
  bool allow = false;
  explicit Rig(const QString& source = {}) {
    w.confirmDiscard = [this] { ++asked; return allow; };
    w.show();
    w.activateWindow();
    // A native desktop may refuse focus to a background process. Pictures still work there.
    const bool active = QTest::qWaitForWindowActive(&w, 2000);
    REQUIRE(active || QGuiApplication::platformName() != QStringLiteral("offscreen"));
    if (!source.isEmpty()) load(source);
    w.canvas().setFocus();
    QCoreApplication::processEvents();
  }
  void load(const QString& source) {
    QTemporaryDir dir;
    const QString path = dir.filePath("t.hlx");
    QFile f(path);
    REQUIRE(f.open(QIODevice::WriteOnly));
    f.write(source.toUtf8());
    f.close();
    REQUIRE(w.openFile(path));
    REQUIRE(w.document().program() != nullptr);
  }
  template <class T> T* get(const char* name) { T* t = w.findChild<T*>(QLatin1String(name)); REQUIRE(t != nullptr); return t; }
  QString label(const char* name) { return get<QLabel>(name)->text(); }
  // The offscreen platform does not reactivate the window after the completion list closes.
  void settle() {
    QCoreApplication::processEvents();
    if (w.isActiveWindow() || QApplication::activePopupWidget() != nullptr) return;
    w.activateWindow();
    static_cast<void>(QTest::qWaitForWindowActive(&w, 2000));
  }
  void key(Qt::Key k, Qt::KeyboardModifiers m = Qt::NoModifier) {
    settle();
    QWidget* f = QApplication::focusWidget();
    QTest::keyClick(f != nullptr ? f : &w, k, m);
    settle();
  }
  void type(const char* s) {
    settle();
    QTest::keyClicks(QApplication::focusWidget(), QLatin1String(s));
    settle();
  }
  template <class F> bool until(F f, int ms = 4000) { return QTest::qWaitFor([&] { return f(); }, ms); }
  MachineState machine() { return *w.engine().state().machine; }
  uint64_t steps() { return w.engine().state().machine->totals.instructions; }
  // Runs one keyboard step and waits for its result.
  void step() {
    const uint64_t before = steps();
    key(Qt::Key_Return);
    REQUIRE(until([&] { return steps() == before + 1; }));
  }
  QString cell(int x, int y) { return QString::fromStdString(w.document().cellText(x, y)); }
};

QString grid(const char* header, const char* rows) { return QStringLiteral("helix 0.1\n") + QLatin1String(header) + QStringLiteral("grid {\n") + QLatin1String(rows) + QStringLiteral("}\n"); }

}  // namespace

TEST(editor, view_keys_and_focus) {
  Rig r;
  Canvas& c = r.w.canvas();
  CHECK(c.hasFocus());
  CHECK(c.view() == View::Colour);
  for (int i = 1; i <= 7; ++i) {
    r.key(Qt::Key_Tab);
    CHECK_EQ(static_cast<int>(c.view()), (static_cast<int>(View::Colour) + i) % 7);
    CHECK(c.hasFocus());
  }
  const int size = c.cellSize();
  r.key(Qt::Key_Equal);
  CHECK(c.cellSize() > size);
  r.key(Qt::Key_Minus);
  CHECK_EQ(c.cellSize(), size);
  auto* panels = r.get<QTabWidget>("panels");
  r.key(Qt::Key_H);
  CHECK(!panels->isVisible());
  r.key(Qt::Key_H);
  CHECK(panels->isVisible());
  r.key(Qt::Key_Tab, Qt::ShiftModifier);
  CHECK(!c.hasFocus());
  r.key(Qt::Key_F6);
  CHECK(c.hasFocus());
  r.key(Qt::Key_Right, Qt::ControlModifier);
  r.key(Qt::Key_Down, Qt::ControlModifier);
  CHECK(c.cursorCell() == QPoint(1, 1));
  r.key(Qt::Key_Right, Qt::ShiftModifier);
  CHECK(c.selection() == QRect(1, 1, 2, 1));
}

TEST(editor, text_entry_suppresses_shortcuts) {
  Rig r;
  const View view = r.w.canvas().view();
  const QString before = r.w.document().source();
  r.key(Qt::Key_F2);
  auto* field = r.get<QLineEdit>("instruction");
  REQUIRE(field->hasFocus());
  r.type("rnhqe=- ");
  CHECK_EQ(field->text(), QStringLiteral("rnhqe=- "));
  CHECK_EQ(r.asked, 0);
  CHECK(r.w.canvas().view() == view);
  CHECK(r.get<QTabWidget>("panels")->isVisible());
  CHECK_EQ(r.w.document().source(), before);
  QTest::qWait(80);
  CHECK_EQ(r.steps(), uint64_t{0});
  r.key(Qt::Key_Escape);
  CHECK(r.w.canvas().hasFocus());
}

TEST(editor, keyboard_edit_and_undo) {
  Rig r(grid("size 4 2\n// kept\nwalker A 0 0 E FREE\n", "  1 2 3 4\n  . . . .\n"));
  const QString before = r.w.document().source();
  r.key(Qt::Key_Right, Qt::ControlModifier);
  r.key(Qt::Key_F2);
  r.type("WAIT(1+2)");
  r.key(Qt::Key_Return);
  CHECK(r.w.canvas().hasFocus());
  CHECK_EQ(r.cell(1, 0), QStringLiteral("WAIT(1+2)"));
  CHECK(r.w.document().source().contains(QStringLiteral("// kept")));
  CHECK(r.w.document().isModified());
  r.key(Qt::Key_Z, Qt::ControlModifier);
  CHECK_EQ(r.w.document().source(), before);
  CHECK_EQ(r.cell(1, 0), QStringLiteral("2"));
  QTest::keySequence(QApplication::focusWidget(), QKeySequence(QKeySequence::Redo));
  CHECK_EQ(r.cell(1, 0), QStringLiteral("WAIT(1+2)"));
  r.key(Qt::Key_Delete);
  CHECK_EQ(r.cell(1, 0), QStringLiteral("."));
  QTest::qWait(60);
  CHECK_EQ(r.steps(), uint64_t{0});  // Return in a field commits the cell and does not step
  // A rejected instruction changes nothing and says why.
  r.key(Qt::Key_F2);
  r.type("WAIT(1+");
  r.key(Qt::Key_Return);
  CHECK_EQ(r.cell(1, 0), QStringLiteral("."));
  CHECK(!r.label("notice").isEmpty());
  // The text stays in place to be corrected.
  CHECK(r.get<QLineEdit>("instruction")->hasFocus());
  r.type("1)");
  r.key(Qt::Key_Return);
  CHECK_EQ(r.cell(1, 0), QStringLiteral("WAIT(1+1)"));
  CHECK(r.w.canvas().hasFocus());
}

TEST(editor, entering_a_row_of_cells) {
  Rig r(grid("size 3 2\nwalker A 0 0 E FREE\n", "  . . .\n  . . .\n"));
  r.key(Qt::Key_F2);
  for (const char* s : {"PLAY(beat/2)", "FIFTH(rand(3))", "7", "8"}) {
    r.type(s);
    r.key(Qt::Key_Return, Qt::ControlModifier);
  }
  CHECK_EQ(r.cell(0, 0) + r.cell(1, 0) + r.cell(2, 0) + r.cell(0, 1), QStringLiteral("PLAY(beat/2)FIFTH(rand(3))78"));
  CHECK(r.w.canvas().cursorCell() == QPoint(1, 1));
  CHECK(r.get<QLineEdit>("instruction")->hasFocus());
}

TEST(editor, typing_explains_and_completes) {
  Rig r(grid("size 2 1\nwalker A 0 0 E FREE\n", "  . .\n"));
  r.key(Qt::Key_F2);
  r.type("fif");
  auto* field = r.get<QLineEdit>("instruction");
  CHECK_EQ(field->completer()->completionCount(), 1);
  CHECK_EQ(field->completer()->currentCompletion(), QStringLiteral("FIFTH(1)"));
  field->clear();
  r.type("COPY(1,");
  CHECK(r.label("meaning").startsWith(QStringLiteral("COPY(x,y,w,h,X,Y): ")));
  QTest::qWait(60);  // state updates leave it alone
  CHECK(r.label("meaning").startsWith(QStringLiteral("COPY(")));
}

TEST(editor, hover_tips_and_line_numbers) {
  Rig r;
  REQUIRE(r.w.openFile(QStringLiteral(HELIX_SOURCE_DIR "/tests/golden/ensemble.hlx")));
  Canvas& c = r.w.canvas();
  const QString tip = c.cellTip(2, 0);
  CHECK(tip.contains(QStringLiteral("SET(level,r1*500)")));
  CHECK(tip.contains(QStringLiteral("Column 2, row 0")));
  CHECK(tip.contains(QStringLiteral("colour")));
  CHECK(tip.contains(QStringLiteral("control value")));
  CHECK(r.until([&] { return c.cellTip(0, 0).contains(QStringLiteral("Walker A (1) is here")); }));
  CHECK(!c.cellTip(7, 0).contains(QStringLiteral("Walker")));
  CHECK(c.cellTip(8, 0).isEmpty());
  CHECK(c.cellTip(0, -1).isEmpty());
  auto* source = dynamic_cast<SourceEdit*>(r.get<QPlainTextEdit>("source"));
  REQUIRE(source != nullptr);
  CHECK(source->gutterWidth() > 0);
  CHECK(source->viewport()->x() >= source->gutterWidth());
  CHECK(source->errorLines().empty());
  QTextCursor at(source->document()->findBlockByNumber(2));
  at.insertText(QStringLiteral("size 0 0 //"));
  CHECK(r.until([&] { return !source->errorLines().empty(); }));
  CHECK_EQ(*source->errorLines().begin(), 3);
  source->undo();
  CHECK(r.until([&] { return source->errorLines().empty(); }));
}
TEST(editor, reference_panel) {
  Rig r(grid("size 2 1\nwalker A 0 0 E FREE\n", "  WAIT(2) .\n"));
  auto* guide = r.get<QTableWidget>("guide");
  CHECK(guide->rowCount() > 130);
  r.get<QLineEdit>("search")->setText("random whole");
  REQUIRE(guide->rowCount() == 1);
  Q_EMIT guide->itemActivated(guide->item(0, 0));
  auto* field = r.get<QLineEdit>("instruction");
  CHECK(field->hasFocus());
  CHECK_EQ(field->text(), QStringLiteral("WAIT(2rand()"));
  r.get<QLineEdit>("search")->setText("octaves");
  Q_EMIT guide->itemActivated(guide->item(0, 0));
  r.key(Qt::Key_Return);
  CHECK_EQ(r.cell(0, 0), QStringLiteral("OCT(1)"));
}

TEST(editor, long_calls_wrap_at_separators) {
  CHECK_EQ(wrapCall("(position,16384)", 11).join('|'), QStringLiteral("(position,|16384)"));
  CHECK_EQ(wrapCall("(beat)", 6).join('|'), QStringLiteral("(beat)"));
  CHECK_EQ(wrapCall("(abcdefghij)", 5).join('|').remove('|'), QStringLiteral("(abcdefghij)"));
  for (const QString& line : wrapCall("(max(beat/4,rand(3)*beat/2))", 9)) CHECK(line.size() <= 9);
}

TEST(editor, small_grids_fill_the_window) {
  Rig r(grid("size 4 1\nwalker A 0 0 E FREE\n", "  . . . .\n"));
  CHECK(r.w.canvas().cellSize() >= 96);
  r.key(Qt::Key_Minus);
  const int chosen = r.w.canvas().cellSize();
  r.w.resize(1000, 600);
  QTest::qWait(30);
  CHECK_EQ(r.w.canvas().cellSize(), chosen);  // a chosen zoom is kept
  r.key(Qt::Key_0);
  CHECK(r.w.canvas().cellSize() > chosen);
}

TEST(editor, transport_buttons) {
  Rig r(grid("size 2 1\nwalker A 0 0 E FREE\n", "  WAIT(beat) .\n"));
  auto* play = r.get<QToolButton>("play");
  CHECK_EQ(play->text(), QStringLiteral("Play"));
  play->click();
  CHECK(r.until([&] { return play->text() == QStringLiteral("Pause"); }));
  CHECK(r.w.canvas().hasFocus());
  play->click();
  CHECK(r.until([&] { return play->text() == QStringLiteral("Play"); }));
  CHECK(r.label("ticks").startsWith(QStringLiteral("beat 1.")));
}

TEST(editor, colour_entry) {
  Rig r(grid("size 4 1\nwalker A 0 0 E FREE\n", "  1 . . .\n"));
  r.get<QComboBox>("kind")->setCurrentIndex(0);
  r.get<QSpinBox>("hue")->setValue(7);
  r.get<QSpinBox>("lightness")->setValue(2);
  auto* field = r.get<QLineEdit>("instruction");
  field->setFocus();
  r.key(Qt::Key_Return);
  CHECK_EQ(int{r.w.document().program()->grid.at(0, 0).colour}, 7 * 3 + 2);
  auto* palette = r.get<QTableWidget>("palette");
  palette->setCurrentCell(3, 1);
  palette->setFocus();
  r.w.canvas().setCursorCell({2, 0});
  r.w.canvas().setCursorCell({3, 0}, true);
  Q_EMIT palette->itemActivated(palette->item(3, 1));
  CHECK_EQ(int{r.w.document().program()->grid.at(2, 0).colour}, 10);
  CHECK_EQ(int{r.w.document().program()->grid.at(3, 0).colour}, 10);
}

TEST(editor, copy_paste_rotate) {
  Rig r(grid("size 4 3\nwalker A 0 0 E FREE\n", "  1 > WAIT(7 + 1) .\n  3 v . .\n  . . . .\n"));
  r.w.canvas().select(QRect(0, 0, 3, 1));
  r.key(Qt::Key_C, Qt::ControlModifier);
  r.w.canvas().setCursorCell({1, 2});
  r.key(Qt::Key_V, Qt::ControlModifier);
  CHECK_EQ(r.cell(1, 2), QStringLiteral("1"));
  CHECK_EQ(r.cell(2, 2), QStringLiteral(">"));
  CHECK_EQ(r.cell(3, 2), r.cell(2, 0));
  r.key(Qt::Key_Z, Qt::ControlModifier);
  CHECK_EQ(r.cell(1, 2) + r.cell(2, 2) + r.cell(3, 2), QStringLiteral("..."));
  const QString before = r.w.document().source();
  r.w.canvas().select(QRect(0, 0, 2, 2));
  r.key(Qt::Key_E);
  CHECK_EQ(r.cell(0, 0) + r.cell(1, 0) + r.cell(0, 1) + r.cell(1, 1), QStringLiteral("31<v"));
  r.key(Qt::Key_Q);
  CHECK_EQ(r.w.document().source(), before);
  r.w.canvas().setCursorCell({3, 2});
  r.key(Qt::Key_V, Qt::ControlModifier);  // three cells do not fit in one column
  CHECK_EQ(r.w.document().source(), before);
}

TEST(editor, diagnostics_keep_last_good_program) {
  Rig r(grid("size 2 1\nwalker A 0 0 E FREE\n", "  1 2\n"));
  auto* source = r.get<QPlainTextEdit>("source");
  const ProgramPtr good = r.w.document().program();
  const QString text = source->toPlainText();
  QTextCursor c(source->document());
  c.setPosition(static_cast<int>(text.indexOf(QStringLiteral("1 2"))));
  c.insertText(QStringLiteral("NOPE "));
  auto* errors = r.get<QLabel>("errors");
  REQUIRE(r.until([&] { return !errors->isHidden(); }));
  CHECK(!errors->text().isEmpty());
  CHECK(!source->extraSelections().isEmpty());
  CHECK(r.w.document().program() == good);
  r.key(Qt::Key_Delete);
  CHECK(source->toPlainText().contains(QStringLiteral("NOPE")));
  r.step();
  CHECK_EQ(r.machine().walkers[0].stack.size(), size_t{1});
  source->undo();
  REQUIRE(r.until([&] { return errors->isHidden(); }));
}

TEST(editor, stepping_the_stack_fixture) {
  Rig r;
  REQUIRE(r.w.openFile(kExamples + "stack.hlx"));
  for (int i = 0; i < 14; ++i) r.step();
  const MachineState m = r.machine();
  CHECK_EQ(m.walkers[0].stack.size(), size_t{1});
  CHECK_EQ(int{m.walkers[0].stack.at(0)}, 25);
  CHECK_EQ(m.walkers[0].x, 0);
  CHECK_EQ(m.walkers[0].y, 3);
  r.w.canvas().setView(View::State);
  REQUIRE(r.until([&] { return r.get<QPlainTextEdit>("details")->toPlainText().contains(QStringLiteral("stack 1   25")); }));
  CHECK(r.until([&] { return r.w.canvas().path().size() == 14; }));
  r.key(Qt::Key_R);
  REQUIRE(r.until([&] { return r.steps() == 0; }));
  CHECK_EQ(r.w.canvas().path().size(), size_t{0});
}

TEST(editor, timestep_run_and_pause) {
  Rig r;
  REQUIRE(r.w.openFile(kExamples + "drift.hlx"));
  r.key(Qt::Key_Return, Qt::ShiftModifier);
  REQUIRE(r.until([&] { return r.steps() == 1; }));
  r.key(Qt::Key_Return, Qt::ShiftModifier);
  REQUIRE(r.until([&] { return r.steps() == 13; }));  // eleven dots and WAIT
  CHECK_EQ(r.machine().walkers[0].x, 1);
  r.key(Qt::Key_Space);
  REQUIRE(r.until([&] { return r.steps() > 60; }));
  CHECK(r.until([&] { return r.label("transport") == QStringLiteral("Playing"); }));  // the label follows the engine
  r.key(Qt::Key_Space);
  REQUIRE(r.until([&] { return r.label("transport") == QStringLiteral("Stopped"); }));
  QTest::qWait(60);
  const uint64_t at = r.steps();
  QTest::qWait(60);
  CHECK_EQ(r.steps(), at);
}

TEST(editor, live_edit_keeps_position_and_logs_tick) {
  Rig r(grid("size 4 1\nwalker A 0 0 E FREE\n", "  WAIT(1) . . .\n"));
  r.key(Qt::Key_Return, Qt::ShiftModifier);
  REQUIRE(r.until([&] { return r.steps() == 1; }));
  const Walker before = r.machine().walkers[0];
  r.w.canvas().setCursorCell({2, 0});
  r.key(Qt::Key_F2);
  r.type("5");
  r.key(Qt::Key_Return);
  REQUIRE(r.until([&] { return r.machine().edits.size() == 1; }));
  const MachineState pending = r.machine();
  CHECK_EQ(pending.walkers[0].x, before.x);
  CHECK_EQ(pending.totals.instructions, uint64_t{1});
  CHECK(pending.grid.at(2, 0).opcode == 0);  // not yet in effect
  const uint64_t tick = pending.edits[0].tick;
  const QString said = QStringLiteral("edit (2,0) 5 takes effect at tick %1").arg(tick);
  REQUIRE(r.until([&] { return r.get<QPlainTextEdit>("log")->toPlainText().contains(said); }));
  r.key(Qt::Key_Return, Qt::ShiftModifier);
  REQUIRE(r.until([&] { return r.machine().edits.empty() && r.steps() > 1; }));
  CHECK(r.machine().grid.at(2, 0).opcode != 0);
  CHECK_EQ(r.machine().walkers[0].stack.size(), size_t{1});
}

TEST(editor, declaration_change_needs_reset) {
  Rig r(grid("size 4 1\nwalker A 0 0 E FREE\n", "  WAIT(1) . . .\n"));
  r.step();
  auto* source = r.get<QPlainTextEdit>("source");
  QTextCursor c(source->document());
  c.setPosition(static_cast<int>(source->toPlainText().indexOf(QStringLiteral("walker"))));
  c.insertText(QStringLiteral("bpm 90\n"));
  REQUIRE(r.w.document().isCurrent());
  CHECK(r.label("transport").contains(QStringLiteral("reset needed")));
  QTest::qWait(60);
  CHECK_EQ(r.steps(), uint64_t{1});
  CHECK(r.w.engine().state().program->milliBpm != r.w.document().program()->milliBpm);
  r.key(Qt::Key_R);
  REQUIRE(r.until([&] { return r.w.engine().state().program == r.w.document().program(); }));
  CHECK_EQ(r.steps(), uint64_t{0});
}

TEST(editor, breakpoints) {
  Rig r(grid("size 4 1\nwalker A 0 0 E FREE\n", "  1 WAIT(1) 2 3\n"));
  auto* table = r.get<QTableWidget>("breakpoints");
  r.w.canvas().setCursorCell({2, 0});
  r.key(Qt::Key_F9);
  CHECK_EQ(table->rowCount(), 1);
  r.key(Qt::Key_Space);
  const auto broken = [&] {  // the engine itself has stopped, and the strip says so
    const UiState s = r.w.engine().state();
    return s.broke && s.transport == sc::Player::State::Stopped && r.label("transport") == QStringLiteral("Breakpoint");
  };
  REQUIRE(r.until(broken));
  CHECK_EQ(r.machine().walkers[0].x, 2);  // paused before the fetch
  CHECK_EQ(r.steps(), uint64_t{2});
  r.key(Qt::Key_Space);  // passes the breakpoint once, then meets it one lap later
  REQUIRE(r.until([&] { return broken() && r.steps() == 6; }));
  CHECK_EQ(r.machine().walkers[0].x, 2);
  // Any cell, walker 1, from the eleventh instruction on.
  table->item(0, 1)->setText({});
  table->item(0, 2)->setText(QStringLiteral("1"));
  table->item(0, 3)->setText(QStringLiteral("n>=0 && s>=11"));
  r.key(Qt::Key_Space);
  REQUIRE(r.until([&] { return broken() && r.steps() >= 10; }));
  CHECK_EQ(r.machine().walkers[0].executed, decltype(Walker::executed){11});
  table->item(0, 2)->setText(QStringLiteral("9"));  // another walker never matches
  r.key(Qt::Key_Space);
  REQUIRE(r.until([&] { return r.steps() > 30; }));
  r.key(Qt::Key_Space);
}

TEST(editor, save_reopen_and_export) {
  QTemporaryDir dir;
  Rig r;
  const QByteArray bytes = "helix 0.1\r\n// two  spaces\r\nsize 2 1\r\nwalker A 0 0 E FREE\r\ngrid {\r\n  1   2\r\n}\r\n";
  const QString path = dir.filePath("a.hlx");
  { QFile f(path); REQUIRE(f.open(QIODevice::WriteOnly)); f.write(bytes); }
  REQUIRE(r.w.openFile(path));
  REQUIRE(r.w.saveTo(path));
  { QFile f(path); REQUIRE(f.open(QIODevice::ReadOnly)); CHECK(f.readAll() == bytes); }
  r.w.canvas().setCursorCell({0, 0});
  r.key(Qt::Key_Delete);
  CHECK(r.w.document().isModified());
  CHECK(!r.w.saveTo(dir.filePath("missing/a.hlx")));
  CHECK(r.w.document().isModified());
  r.key(Qt::Key_S, Qt::ControlModifier);
  CHECK(!r.w.document().isModified());
  Rig again;
  REQUIRE(again.w.openFile(path));
  CHECK_EQ(again.w.document().source(), r.w.document().source());
  CHECK_EQ(again.cell(0, 0) + again.cell(1, 0), QStringLiteral(".2"));
  const QString out = dir.filePath("e.hlx");
  again.w.exportTo(out);
  REQUIRE(again.until([&] { return QFile::exists(out); }));
  CHECK(again.w.openFile(out));
  CHECK_EQ(QDir(dir.path()).entryList(QDir::Files).size(), qsizetype{2});  // no temporary files left
}

TEST(editor, new_document_guard) {
  Rig r(grid("size 2 1\nwalker A 0 0 E FREE\n", "  1 2\n"));
  r.key(Qt::Key_Delete);
  const QString edited = r.w.document().source();
  r.key(Qt::Key_N);
  CHECK_EQ(r.asked, 1);
  CHECK_EQ(r.w.document().source(), edited);
  CHECK(!r.w.close());
  CHECK_EQ(r.asked, 2);
  r.allow = true;
  r.key(Qt::Key_N);
  CHECK_EQ(r.w.document().program()->width, 32);
  CHECK(!r.w.document().isModified());
  r.key(Qt::Key_N);  // unchanged, so there is nothing to ask
  CHECK_EQ(r.asked, 3);
}

TEST(editor, broken_document_never_runs_the_previous_one) {
  Rig r(grid("size 2 1\nwalker A 0 0 E FREE\n", "  1 2\n"));
  QTemporaryDir dir;
  const QString path = dir.filePath("bad.hlx");
  { QFile f(path); REQUIRE(f.open(QIODevice::WriteOnly)); f.write("helix 0.1\nsize 2 1\n"); }
  REQUIRE(r.w.openFile(path));
  CHECK(r.w.document().program() == nullptr);
  for (Qt::Key k : {Qt::Key_Space, Qt::Key_Return, Qt::Key_R, Qt::Key_Delete, Qt::Key_Q, Qt::Key_F2}) r.key(k);
  r.w.canvas().setFocus();
  for (int i = 0; i < 7; ++i) { r.key(Qt::Key_Tab); r.w.canvas().grab(); }
  QTest::qWait(80);
  CHECK_EQ(r.steps(), uint64_t{0});
}

TEST(editor, opening_is_silent) {
  Rig r;
  REQUIRE(r.w.openFile(kExamples + "drift.hlx"));
  QTest::qWait(100);
  const UiState s = r.w.engine().state();
  CHECK(!s.connected);
  CHECK(s.transport == sc::Player::State::Stopped);
  CHECK_EQ(s.machine->totals.instructions, uint64_t{0});
}

// Answers the handshake and reports whatever synth count the test sets.
struct ScriptedServer final : sc::Transport {
  struct Control { std::atomic<int32_t> synths{0}; std::atomic<bool> dead{false}; };
  std::shared_ptr<Control> control;
  std::deque<sc::Bytes> replies;
  explicit ScriptedServer(std::shared_ptr<Control> c) : control(std::move(c)) {}
  void reply(const sc::OscMessage& m) { replies.push_back(sc::encodeMessage(m)); }
  bool send(std::span<const uint8_t> datagram) override {
    if (control->dead) return true;
    const auto packet = sc::decodePacket(datagram);
    if (!packet) return true;
    for (const sc::OscMessage& m : packet->messages) {
      if (m.address == "/status") reply({"/status.reply", {int32_t{1}, int32_t{0}, control->synths.load(), int32_t{2}, int32_t{0}, 0.1f, 0.2f, 48000.0, 48000.0}});
      else if (m.address == "/notify" && m.integer(0) == 1) reply({"/done", {std::string("/notify"), int32_t{1}, int32_t{32}}});
      else if (m.address == "/version") reply({"/version.reply", {std::string("scripted"), int32_t{1}, int32_t{2}, std::string(".3")}});
      else if (m.address == "/sync") reply({"/synced", {m.integer(0).value_or(0)}});
    }
    return true;
  }
  std::optional<sc::Bytes> receive(uint64_t) override {
    if (replies.empty()) return std::nullopt;
    auto first = std::move(replies.front());
    replies.pop_front();
    return first;
  }
};

TEST(editor, server_strip_follows_the_server_while_stopped) {
  Rig r;
  REQUIRE(r.w.openFile(kExamples + "drift.hlx"));
  const auto control = std::make_shared<ScriptedServer::Control>();
  control->synths = 2;
  r.w.engine().connectServer(std::make_unique<ScriptedServer>(control), {});
  REQUIRE(r.until([&] { return r.label("server").contains("2 synths"); }));
  control->synths = 0;
  CHECK(r.until([&] { return r.label("server").contains("0 synths"); }));
  r.w.engine().disconnectServer();
  CHECK(r.until([&] { return r.label("server").contains("no server"); }));
  CHECK(r.until([&] { return r.label("notice") == QStringLiteral("Disconnected"); }));
  r.w.engine().connectServer(std::make_unique<ScriptedServer>(control), {});
  REQUIRE(r.until([&] { return r.label("server").contains("0 synths"); }));
  control->dead = true;
  CHECK(r.until([&] { return r.label("server").contains("no server"); }, 10000));
}

TEST(editor, brush_paints_cells) {
  Rig r;
  REQUIRE(r.w.openFile(QStringLiteral(HELIX_SOURCE_DIR "/tests/golden/ensemble.hlx")));
  Canvas& c = r.w.canvas();
  const auto mouse = [&](QEvent::Type type, QPoint cell, Qt::KeyboardModifiers keys) {
    const QPointF at = c.cellCentre(cell.x(), cell.y());
    QMouseEvent e(type, at, c.viewport()->mapToGlobal(at), Qt::LeftButton, Qt::LeftButton, keys);
    QApplication::sendEvent(c.viewport(), &e);
  };
  const auto colour = [&](int x, int y) { return int(r.w.document().program()->grid.at(x, y).colour); };
  const int before = colour(5, 4);
  mouse(QEvent::MouseButtonPress, {5, 4}, Qt::AltModifier);  // no colour chosen yet
  CHECK_EQ(colour(5, 4), before);
  CHECK(r.label("notice").contains("Choose a colour"));
  auto* palette = r.w.findChild<QTableWidget*>("palette");
  REQUIRE(palette != nullptr);
  c.setCursorCell({0, 4});
  Q_EMIT palette->itemClicked(palette->item(7, 1));
  CHECK_EQ(colour(0, 4), 22);
  mouse(QEvent::MouseButtonPress, {2, 4}, Qt::AltModifier);
  mouse(QEvent::MouseMove, {3, 4}, Qt::AltModifier);
  mouse(QEvent::MouseMove, {3, 4}, Qt::AltModifier);
  mouse(QEvent::MouseMove, {4, 4}, Qt::AltModifier);
  CHECK_EQ(colour(1, 4), before);
  for (int x = 2; x <= 4; ++x) CHECK_EQ(colour(x, 4), 22);
  CHECK(c.selection() == QRect(4, 4, 1, 1));
  mouse(QEvent::MouseMove, {6, 4}, Qt::NoModifier);  // a plain drag still selects
  CHECK_EQ(c.selection().width(), 3);
  CHECK_EQ(colour(6, 4), before);
}

TEST(editor, examples_menu) {
  Rig r;
  auto* menu = r.w.findChild<QMenu*>("examples");
  REQUIRE(menu != nullptr);
  CHECK(menu->isEnabled());
  QStringList names;
  for (QAction* a : menu->actions()) names << a->text();
  for (const char* piece : {"acid.hlx", "acidjazz.hlx", "arc.hlx", "colours.hlx", "dice.hlx", "euclid.hlx", "glasshouse.hlx", "nibble.hlx", "round.hlx", "wander.hlx"}) CHECK(names.contains(QLatin1String(piece)));
  REQUIRE(!menu->actions().isEmpty());
  for (QAction* a : menu->actions()) {  // every one opens, compiles and finds its SynthDef
    a->trigger();
    CHECK(r.w.windowTitle().startsWith(a->text()));
    CHECK(r.w.canvas().shownGrid() != nullptr);
    CHECK(r.get<QLabel>("errors")->isHidden());
  }
}

TEST(editor, right_click_and_drop) {
  Rig r;
  REQUIRE(r.w.openFile(QStringLiteral(HELIX_SOURCE_DIR "/tests/golden/ensemble.hlx")));
  Canvas& c = r.w.canvas();
  auto* menu = r.w.findChild<QMenu*>("gridMenu");
  REQUIRE(menu != nullptr);
  QStringList names;
  for (QAction* a : menu->actions()) names << a->text().remove(QLatin1Char('&'));
  for (const char* want : {"Edit cell (F2)", "Cut", "Copy", "Paste", "Clear cells (Delete)", "Walker at cursor... (W)", "Toggle breakpoint at cursor"})
    CHECK(names.contains(QLatin1String(want)));
  // A right-click moves the cursor to the cell under it, unless that cell is already selected.
  c.setCursorCell({0, 0});
  QPoint corner;
  for (int x = 0; x < c.viewport()->width() && corner.isNull(); ++x)
    for (int y = 0; y < c.viewport()->height() && corner.isNull(); ++y)
      if (!c.cellTip(0, 0).isEmpty() && c.viewport()->rect().contains(x, y)) {
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(x, y), c.viewport()->mapToGlobal(QPointF(x, y)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        c.setCursorCell({5, 3});
        QApplication::sendEvent(c.viewport(), &press);
        if (c.cursorCell() == QPoint(1, 1)) corner = {x, y};  // the first pixel of cell 1,1
      }
  REQUIRE(!corner.isNull());
  c.setCursorCell({1, 1});
  c.setCursorCell({2, 1}, true);
  const QPoint step = corner + QPoint(1, 1);
  const auto rightClick = [&](QPoint at) {
    QContextMenuEvent e(QContextMenuEvent::Mouse, at, c.viewport()->mapToGlobal(at));
    QApplication::sendEvent(c.viewport(), &e);
  };
  rightClick(step);
  CHECK(menu->isVisible());
  CHECK_EQ(c.selection().width(), 2);  // inside the selection, so it is kept
  menu->hide();
  c.setCursorCell({4, 4});
  rightClick(step);
  CHECK(menu->isVisible());
  CHECK(c.cursorCell() == QPoint(1, 1));
  menu->hide();
  rightClick(QPoint(0, 0));  // on the backdrop, outside the grid
  CHECK(!menu->isVisible());
  for (QAction* a : menu->actions())
    if (a->text().contains(QStringLiteral("breakpoint"))) a->trigger();
  CHECK(c.cellTip(1, 1).contains(QStringLiteral("Breakpoint")));

  // Dropping a piece opens it. Anything else is refused.
  const auto drop = [&](const QString& path) {
    QMimeData data;
    data.setUrls({QUrl::fromLocalFile(path)});
    QDragEnterEvent enter(QPoint(20, 20), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&r.w, &enter);
    if (!enter.isAccepted()) return false;
    QDropEvent release(QPointF(20, 20), Qt::CopyAction, &data, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&r.w, &release);
    return true;
  };
  CHECK(!drop(QStringLiteral(HELIX_SOURCE_DIR "/README.md")));
  CHECK(r.w.windowTitle().startsWith(QStringLiteral("ensemble.hlx")));
  CHECK(drop(QStringLiteral(HELIX_SOURCE_DIR "/examples/live/scale.hlx")));
  CHECK(r.w.windowTitle().startsWith(QStringLiteral("scale.hlx")));
  CHECK(r.get<QLabel>("errors")->isHidden());
}

TEST(editor, recent_files_and_walker_names) {
  QFile::remove(QDir(qEnvironmentVariable("HELIX_CONFIG_DIR")).filePath("recent.txt"));
  const QString scale = QStringLiteral(HELIX_SOURCE_DIR "/examples/live/scale.hlx"), dice = QStringLiteral(HELIX_SOURCE_DIR "/examples/live/dice.hlx");
  {
    Rig r;
    auto* menu = r.w.findChild<QMenu*>("recent");
    REQUIRE(menu != nullptr);
    CHECK(!menu->isEnabled());
    REQUIRE(r.w.openFile(scale));
    REQUIRE(r.w.openFile(dice));
    REQUIRE(r.w.openFile(scale));  // moves to the front, without a second entry
    CHECK(!r.w.openFile(QStringLiteral("/no/such/piece.hlx")));
    CHECK(menu->isEnabled());
    QStringList paths;
    for (QAction* a : menu->actions())
      if (a->data().isValid()) paths << a->data().toString();
    CHECK_EQ(paths.size(), qsizetype{2});
    CHECK_EQ(QFileInfo(paths.value(0)).fileName(), QStringLiteral("scale.hlx"));
    CHECK_EQ(QFileInfo(paths.value(1)).fileName(), QStringLiteral("dice.hlx"));
    // Declared walkers are known by name. dice.hlx starts bass on 0,0 and lead on 0,1.
    REQUIRE(r.w.openFile(dice));
    CHECK(r.until([&] { return r.w.canvas().walkerName(1) == QStringLiteral("bass"); }));  // once the engine has it
    CHECK_EQ(r.w.canvas().walkerName(2), QStringLiteral("lead"));
    CHECK(r.w.canvas().walkerName(3).isEmpty());
    CHECK(r.w.canvas().cellTip(0, 1).contains(QStringLiteral("Walker lead (2) is here")));
  }
  Rig again;  // the list outlives the window
  auto* menu = again.w.findChild<QMenu*>("recent");
  REQUIRE(menu != nullptr && menu->actions().size() >= 3);
  CHECK_EQ(QFileInfo(menu->actions().first()->data().toString()).fileName(), QStringLiteral("dice.hlx"));
  menu->actions().at(1)->trigger();
  CHECK(again.w.windowTitle().startsWith(QStringLiteral("scale.hlx")));
  menu = again.w.findChild<QMenu*>("recent");
  menu->actions().last()->trigger();  // Clear this list
  CHECK(!menu->isEnabled());
}

TEST(editor, every_action_is_in_a_menu) {
  Rig r;
  QStringList names;
  for (QAction* m : r.w.menuBar()->actions())
    for (QAction* a : m->menu()->actions()) names << a->text().remove(QLatin1Char('&'));
  const QString all = names.join(QLatin1Char('\n'));
  for (const char* key : {"(Space)", "(Return)", "(Shift+Return)", "(=)", "(-)", "(0)", "(Q)", "(E)", "(Tab)", "(H)", "(R)", "(N)", "(F2)", "(Delete)"})
    CHECK(all.contains(QLatin1String(key)));
}

TEST(editor, views_paint) {
  Rig r;
  const QString shots = qEnvironmentVariable("HELIX_SHOTS");
  REQUIRE(r.w.openFile(qEnvironmentVariable("HELIX_SHOT_FILE", QStringLiteral(HELIX_SOURCE_DIR "/tests/golden/ensemble.hlx"))));
  r.w.canvas().setCursorCell({3, 1});
  r.key(Qt::Key_F9);
  for (int i = 0; i < 40; ++i) {
    const uint64_t before = r.steps();
    r.key(Qt::Key_Return);
    if (!r.until([&] { return r.steps() != before; }, 500)) break;
  }
  std::vector<QImage> seen;
  for (int i = 0; i < 7; ++i) {
    r.w.canvas().setView(static_cast<View>(i));
    QTest::qWait(30);
    const QImage image = r.w.canvas().grab().toImage();
    for (const QImage& other : seen) CHECK(!(image == other));
    seen.push_back(image);
    if (!shots.isEmpty()) CHECK(r.w.grab().save(QDir(shots).filePath(viewName(static_cast<View>(i)) + ".png")));
  }
  auto* panels = r.get<QTabWidget>("panels");
  for (int i = 0; !shots.isEmpty() && i < panels->count(); ++i) {
    panels->setCurrentIndex(i);
    QTest::qWait(30);
    CHECK(r.w.grab().save(QDir(shots).filePath(QStringLiteral("panel-") + panels->tabText(i) + ".png")));
  }
}

// Paths mark the borders between cells and leave the middle, where the labels are, clear.
TEST(editor, topology_labels_clear) {
  Rig r(grid("size 4 2\nwalker A 0 0 E FREE\n", "  . . . .\n  . . . .\n"));
  for (int i = 0; i < 6; ++i) {
    const uint64_t before = r.steps();
    r.key(Qt::Key_Return);
    REQUIRE(r.until([&] { return r.steps() != before; }));
  }
  Canvas& c = r.w.canvas();
  REQUIRE(r.until([&] { return c.path().size() == 6; }));
  c.setCursorCell({0, 1});
  c.setView(View::Topology);
  const QImage image = c.viewport()->grab().toImage();
  const double dpr = image.devicePixelRatio();
  const int cell = c.cellSize();
  const auto dark = [&](QPoint p) { return qGray(image.pixel(QPoint(static_cast<int>(p.x() * dpr), static_cast<int>(p.y() * dpr)))) < 100; };
  for (int x = 0; x < 4; ++x) {
    CHECK(!dark(c.cellCentre(x, 0) + QPoint(cell / 5, 0)));
    CHECK(!dark(c.cellCentre(x, 0) - QPoint(cell / 5, 0)));
  }
  for (int x = 0; x < 3; ++x) CHECK(dark(c.cellCentre(x, 0) + QPoint(cell / 2, 0)));
  for (int x = 1; x < 3; ++x) CHECK(!dark(c.cellCentre(x, 1) + QPoint(cell / 2, 0)));
}

TEST(editor, large_grid) {
  QString rows;
  for (int y = 0; y < 256; ++y) rows += QStringLiteral("  ") + QStringLiteral("[3.1,1]+ ").repeated(256).trimmed() + QLatin1Char('\n');
  Rig r(QStringLiteral("helix 0.1\nsize 256 256\nwalker A 0 0 E FREE\ngrid {\n") + rows + QStringLiteral("}\n"));
  Canvas& c = r.w.canvas();
  QElapsedTimer t;
  t.start();
  for (int i = 0; i < 10; ++i) c.grab();
  std::printf("    paint at 40 px cells: %.1f ms\n", static_cast<double>(t.elapsed()) / 10);
  c.zoom(-20);
  t.restart();
  for (int i = 0; i < 10; ++i) c.grab();
  std::printf("    paint at 6 px cells: %.1f ms\n", static_cast<double>(t.elapsed()) / 10);
  c.setCursorCell({255, 255});
  t.restart();
  r.key(Qt::Key_Delete);
  std::printf("    one grid edit: %lld ms\n", static_cast<long long>(t.elapsed()));
  CHECK_EQ(r.cell(255, 255), QStringLiteral("."));
}

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QTemporaryDir config;  // the recent-files list stays out of the real settings
  qputenv("HELIX_CONFIG_DIR", config.path().toUtf8());
  const std::string filter = argc > 1 ? argv[1] : "";
  int failed = 0, ran = 0;
  for (const auto& c : check::cases()) {
    if (!filter.empty() && filter != c.name) continue;
    const int before = check::failures();
    try { c.run(); } catch (const check::Abort&) {}
    const bool ok = check::failures() == before;
    failed += !ok;
    ++ran;
    std::printf("%s %s.%s\n", ok ? "ok  " : "FAIL", c.suite.c_str(), c.name.c_str());
    std::fflush(stdout);
  }
  std::printf("%d case(s), %d assertion(s), %d failed\n", ran, check::assertions(), failed);
  return failed != 0 || ran == 0 ? 1 : 0;
}

TEST(editor, settings_keep_comments_and_undo) {
  Rig r(grid("size 3 2 // small\nbpm 90 // slow\nwalker A 0 0 E FREE\n", "  WAIT(1) . [3.1]. // top\n  // between\n  . 1 2 // low\n"));
  Document& d = r.w.document();
  const QString before = d.source();
  REQUIRE(d.configure(5, 3, {{"bpm", "120.5"}, {"root", "220.0"}}));
  CHECK_EQ(d.source(), grid("size 5 3 // small\nroot 220.0\nbpm 120.5 // slow\nwalker A 0 0 E FREE\n",
                            "  WAIT(1) . [3.1]. . . // top\n  // between\n  . 1 2 . . // low\n  . . . . .\n"));
  r.key(Qt::Key_Z, Qt::ControlModifier);
  CHECK_EQ(d.source(), before);
  REQUIRE(d.configure(2, 1, {}));
  CHECK_EQ(d.source(), grid("size 2 1 // small\nbpm 90 // slow\nwalker A 0 0 E FREE\n", "  WAIT(1) . // top\n  // between\n// low\n"));
  r.key(Qt::Key_Z, Qt::ControlModifier);
  CHECK_EQ(d.source(), before);
  // A refused change alters nothing.
  CHECK(!d.configure(3, 2, {{"bpm", "0"}}));
  CHECK(!d.configure(3, 2, {{"seed", "many"}}));
  CHECK_EQ(d.source(), before);
}

TEST(editor, walker_edits) {
  Rig r(grid("size 4 2\nwalker A 3 1 E FREE // lead\n", "  . . . .\n  . . . .\n"));
  Document& d = r.w.document();
  WalkerDecl w;
  w.name = "B";
  w.dir = 2;
  w.mode = Mode::Relative;
  REQUIRE(d.setWalker(-1, w));
  CHECK(d.source().contains("walker A 3 1 E FREE // lead\nwalker B 0 0 S RELATIVE\n"));
  w = d.program()->walkers[0];
  w.dir = 6;
  REQUIRE(d.setWalker(0, w));
  CHECK(d.source().contains("walker A 3 1 N FREE // lead\n"));
  w.name = "B";
  CHECK(!d.setWalker(0, w));  // the name is taken
  CHECK(!d.configure(3, 2, {}));  // a walker would fall off the grid
  CHECK(r.label("notice").contains("outside the grid"));
  REQUIRE(d.removeWalker(0));
  CHECK_EQ(d.program()->walkers.size(), size_t{1});
  CHECK(!d.removeWalker(0));  // a program needs one
}

namespace {
// Runs `use` on the next modal dialog.
template <class F> void inDialog(F use) {
  auto* wait = new QTimer(qApp);
  QObject::connect(wait, &QTimer::timeout, wait, [use, wait] {
    auto* d = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    if (d == nullptr) return;
    wait->stop();
    wait->deleteLater();
    use(*d);
    if (d->isVisible()) d->reject();
  });
  wait->start(5);
}
void press(QDialog& d, QDialogButtonBox::StandardButton b) { d.findChild<QDialogButtonBox*>()->button(b)->click(); }
}  // namespace

TEST(editor, dialogs_edit_the_piece) {
  Rig r(grid("size 4 2\nwalker A 0 0 E FREE\n", "  WAIT(1) . . .\n  . . . .\n"));
  r.key(Qt::Key_Right, Qt::ControlModifier);
  inDialog([](QDialog& d) {
    CHECK_EQ(d.findChild<QLineEdit*>("walkerName")->text(), QStringLiteral("B"));
    CHECK(d.findChild<QPushButton*>("walkerRemove") == nullptr);
    d.findChild<QLineEdit*>("walkerName")->setText("A");
    press(d, QDialogButtonBox::Ok);
    CHECK(d.isVisible());  // refused, so it stays open
    d.findChild<QLineEdit*>("walkerName")->setText("lead");
    d.findChild<QComboBox*>("walkerHeading")->setCurrentIndex(2);
    press(d, QDialogButtonBox::Ok);
  });
  r.key(Qt::Key_W);
  CHECK(r.w.document().source().contains("walker lead 1 0 S FREE\n"));
  inDialog([](QDialog& d) { d.findChild<QPushButton*>("walkerRemove")->click(); });
  r.key(Qt::Key_W);
  CHECK(!r.w.document().source().contains("lead"));
  inDialog([](QDialog& d) {
    d.findChild<QDoubleSpinBox*>("pieceTempo")->setValue(97.5);
    d.findChild<QSpinBox*>("pieceWidth")->setValue(6);
    press(d, QDialogButtonBox::Ok);
  });
  r.key(Qt::Key_I, Qt::ControlModifier);
  CHECK(r.w.document().source().contains("size 6 2\nbpm 97.5\n"));
  CHECK_EQ(r.w.document().program()->milliBpm, 97500u);
  // Opening and accepting without a change leaves the text alone.
  const QString same = r.w.document().source();
  inDialog([](QDialog& d) { press(d, QDialogButtonBox::Ok); });
  r.key(Qt::Key_I, Qt::ControlModifier);
  CHECK(QApplication::activeModalWidget() == nullptr);
  CHECK_EQ(r.w.document().source(), same);
}

TEST(editor, let_change_reaches_the_running_piece) {
  Rig r(grid("size 4 1\nlet gap 5\nwalker A 0 0 E FREE\n", "  WAIT(gap) {gap} WAIT(3) .\n"));
  r.key(Qt::Key_Return, Qt::ShiftModifier);
  REQUIRE(r.until([&] { return r.steps() == 1; }));
  CHECK_EQ(r.machine().walkers[0].wake, uint64_t{5});
  // An edit may take a timestamp of its own before the walker wakes.
  const auto wake = [&](uint64_t tick) {
    for (int i = 0; i < 5 && r.machine().walkers[0].wake != tick; ++i) {
      r.key(Qt::Key_Return, Qt::ShiftModifier);
      static_cast<void>(r.until([&] { return r.machine().walkers[0].wake == tick; }, 200));
    }
    CHECK_EQ(r.machine().walkers[0].wake, tick);
  };
  auto* source = r.get<QPlainTextEdit>("source");
  source->setPlainText(source->toPlainText().replace("let gap 5", "let step 6\nlet gap step+1"));
  REQUIRE(r.w.document().isCurrent());
  CHECK(!r.label("transport").contains("reset"));
  REQUIRE(r.until([&] { return r.machine().edits.size() == 2; }));  // only the cells that use it
  wake(8);  // 5, then WAIT(3)
  CHECK(r.machine().walkers[0].stack == std::vector<int32_t>{7});
  // The grid keeps showing the name, not what was sent.
  CHECK(r.until([&] { return r.machine().edits.empty(); }));
  CHECK_EQ(r.w.canvas().cellLabel(0, 0), QStringLiteral("WAIT(gap)"));
  // A cell typed now uses the new value too.
  r.w.canvas().setCursorCell({3, 0});
  r.key(Qt::Key_F2);
  r.type("{gap*2}");
  r.key(Qt::Key_Return);
  REQUIRE(r.until([&] { return r.machine().edits.size() == 1; }));
  wake(15);  // 8, then WAIT(gap) again
  CHECK(r.machine().walkers[0].stack == (std::vector<int32_t>{7, 14}));
}

TEST(editor, names_complete_inside_brackets) {
  Rig r(grid("size 2 1\nlet tune 1\nlet tulip 2\nwalker A 0 0 E FREE\n", "  . .\n"));
  auto* field = r.get<QLineEdit>("instruction");
  auto* c = field->completer();
  r.key(Qt::Key_F2);
  r.type("tu");  // names are not instructions
  CHECK_EQ(c->completionCount(), 0);
  field->clear();
  r.type("FIFTH(2+tu");
  CHECK_EQ(c->completionCount(), 2);
  r.type("n");
  REQUIRE(c->completionCount() == 1);
  CHECK_EQ(c->currentCompletion(), QStringLiteral("FIFTH(2+tune"));
  r.type("e)");
  CHECK_EQ(c->completionCount(), 0);
  r.key(Qt::Key_Return);
  CHECK_EQ(r.cell(0, 0), QStringLiteral("FIFTH(2+tune)"));
  r.key(Qt::Key_F2);
  r.type("WAIT(eu");
  CHECK_EQ(c->currentCompletion(), QStringLiteral("WAIT(euclid("));
  auto* popup = c->popup();
  if (popup->isVisible()) {
    QTest::keyClick(popup, Qt::Key_Down);
    QTest::keyClick(popup, Qt::Key_Return);
    CHECK_EQ(field->text(), QStringLiteral("WAIT(euclid("));
  }
  field->setText("WAIT(3");
  field->setFocus();
  r.type("2");
  CHECK_EQ(c->completionCount(), 0);
}

TEST(editor, breakpoints_use_names) {
  Rig r(grid("size 4 1\nlet late s>=2\nwalker A 0 0 E FREE\n", "  1 2 3 WAIT(1)\n"));
  auto* breaks = r.get<QTableWidget>("breakpoints");
  r.key(Qt::Key_F9);
  breaks->item(0, 1)->setText("");
  breaks->item(0, 3)->setText("late");
  r.key(Qt::Key_Space);
  REQUIRE(r.until([&] { return r.label("transport") == QStringLiteral("Breakpoint"); }));
  CHECK_EQ(r.steps(), uint64_t{2});
}
