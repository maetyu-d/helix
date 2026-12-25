#pragma once
#include <QMainWindow>

#include "canvas.hpp"
#include "document.hpp"

class QComboBox;
class QToolButton;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QSpinBox;
class QTabBar;
class QTabWidget;
class QTableWidget;

namespace helix::editor {

class Completer;

class MainWindow : public QMainWindow {
  Q_OBJECT
 public:
  explicit MainWindow(QWidget* parent = nullptr);
  ~MainWindow() override;

  bool openFile(const QString& path);
  bool saveTo(const QString& path);
  void exportTo(const QString& path);

  Document& document() { return *document_; }
  Canvas& canvas() { return *canvas_; }
  Engine& engine() { return *engine_; }
  // Replaceable in tests. Returns true when unsaved changes may be dropped.
  std::function<bool()> confirmDiscard;

 public Q_SLOTS:
  void newDocument();
  void toggleRun();
  void reset();
  void step();
  void stepTick();

 protected:
  void keyPressEvent(QKeyEvent* e) override;
  void closeEvent(QCloseEvent* e) override;
  void dragEnterEvent(QDragEnterEvent* e) override;
  void dropEvent(QDropEvent* e) override;
  bool eventFilter(QObject* watched, QEvent* e) override;

 private:
  void buildCentre();
  void buildInspector();
  void buildState();
  void buildBreakpoints();
  void buildMenus();
  void buildReference();
  void filterReference(const QString& filter);
  void insertReference(int row);
  void loaded();
  void onCompiled(bool ok);
  void refresh();
  void refreshStrip();
  void refreshState();
  void refreshInspector();
  bool applyInspector();
  void commitCell(bool onward);
  void paint(uint8_t colour);
  void clearSelection();
  void rotateSelection(bool clockwise);
  void addBreakpointRow();
  void toggleBreakpoint();
  void updateBreakpoints();
  void say(const QString& text);
  void updateTitle();
  void connectDialog();
  void pieceDialog();
  void walkerDialog();
  bool running() const;
  bool ready();

  QPlainTextEdit* source_ = nullptr;
  Document* document_ = nullptr;
  Canvas* canvas_ = nullptr;
  Engine* engine_ = nullptr;
  QTabBar* views_ = nullptr;
  QTabWidget* panels_ = nullptr;
  QWidget *inspector_ = nullptr, *stateTab_ = nullptr;
  QStringList recentFiles() const;
  void writeRecent(const QStringList& paths);
  void noteRecent(const QString& path);
  void rebuildRecent();
  QMenu* recent_ = nullptr;
  QLabel* stateMark_ = nullptr;
  int brush_ = -1;  // colour last painted, for Alt-drag
  int shownLook_ = -1, shownLink_ = -1;  // what the icons show now
  QList<QAction*> gridActions_;  // nullptr marks a separator
  QLabel *position_ = nullptr, *fullText_ = nullptr, *meaning_ = nullptr, *sourceErrors_ = nullptr;
  QSpinBox *column_ = nullptr, *row_ = nullptr, *hue_ = nullptr, *light_ = nullptr;
  QComboBox* kind_ = nullptr;
  QLineEdit *value_ = nullptr, *instruction_ = nullptr;
  QTableWidget *palette_ = nullptr, *walkers_ = nullptr, *breaks_ = nullptr;
  Completer* names_ = nullptr;
  QLineEdit* search_ = nullptr;
  QTableWidget* guide_ = nullptr;
  QToolButton *play_ = nullptr, *connect_ = nullptr;
  QPlainTextEdit *details_ = nullptr, *log_ = nullptr;
  QLabel *transport_ = nullptr, *ticks_ = nullptr, *active_ = nullptr, *server_ = nullptr, *faults_ = nullptr, *notice_ = nullptr;

  UiState state_;
  ProgramPtr applied_;          // what the running session was last told about
  bool touched_ = false;        // the session has run since its last reset
  bool needsReset_ = false;
  bool filling_ = false;
  uint64_t serial_ = 0;
  uint32_t selectedWalker_ = 1;
};

}  // namespace helix::editor
