#include "mainwindow.hpp"

#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QComboBox>
#include <QCompleter>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSaveFile>
#include <QSpinBox>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBlock>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

#include "helix/text.hpp"
#include "helix/tuning.hpp"
#include "completer.hpp"
#include "reference.hpp"
#include <QDir>
#include <QStandardPaths>
#include <QDragEnterEvent>
#include <QMimeData>
#include "sourceedit.hpp"
#include "theme.hpp"

namespace helix::editor {
namespace {

QString text(std::string_view s) { return QString::fromUtf8(s.data(), static_cast<qsizetype>(s.size())); }

// The first of the places examples can be: inside the bundle, beside the program, the usual
// shared folder, or the source tree this was built from.
QString examplesDir() {
  const QString app = QCoreApplication::applicationDirPath();
  for (const QString& d : {app + QStringLiteral("/../Resources/examples"), app + QStringLiteral("/examples"),
                           app + QStringLiteral("/../share/helix/examples"), QStringLiteral(HELIX_EXAMPLES_DIR)})
    if (!QDir(d).entryList({QStringLiteral("*.hlx")}, QDir::Files).isEmpty()) return QDir(d).absolutePath();
  return {};
}

constexpr int kBarHeight = 36;  // the view tabs and the panel tabs share one line

bool isTextEntry(const QWidget* w) {
  if (w == nullptr) return false;
  if (const auto* t = qobject_cast<const QPlainTextEdit*>(w)) return !t->isReadOnly();
  return qobject_cast<const QLineEdit*>(w) != nullptr || qobject_cast<const QAbstractSpinBox*>(w) != nullptr ||
         qobject_cast<const QComboBox*>(w) != nullptr;
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
  applyTheme();
  setAcceptDrops(true);
  resize(1280, 720);
  source_ = new SourceEdit;
  source_->setFont(fixedFont());
  source_->setLineWrapMode(QPlainTextEdit::NoWrap);
  source_->setTabChangesFocus(true);
  source_->setAccessibleName(tr("Source text"));
  document_ = new Document(source_->document(), this);
  highlightSource(source_->document());
  confirmDiscard = [this] {
    QMessageBox box(QMessageBox::Warning, tr("Unsaved changes"), tr("Save the changes to this document first?"),
                    QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, this);
    const int answer = box.exec();
    if (answer == QMessageBox::Discard) return true;
    if (answer != QMessageBox::Save) return false;
    QString path = document_->path();
    if (path.isEmpty()) path = QFileDialog::getSaveFileName(this, tr("Save"), {}, tr("HELIX (*.hlx)"));
    return !path.isEmpty() && saveTo(path);
  };

  buildCentre();
  document_->setSource(QString::fromStdString(newDocumentSource(32, 32)), {});
  applied_ = document_->program();
  engine_ = new Engine(applied_, this);
  buildMenus();
  connect(document_, &Document::compiled, this, &MainWindow::onCompiled);
  connect(document_, &Document::message, this, &MainWindow::say);
  connect(source_->document(), &QTextDocument::modificationChanged, this, &MainWindow::updateTitle);
  connect(engine_, &Engine::updated, this, &MainWindow::refresh);
  connect(engine_, &Engine::message, this, &MainWindow::say);
  connect(canvas_, &Canvas::cursorChanged, this, &MainWindow::refreshInspector);
  connect(canvas_, &Canvas::brushRequested, this, [this] {
    if (brush_ < 0) say(tr("Choose a colour in the palette first. Alt-drag then paints with it."));
    else paint(static_cast<uint8_t>(brush_));
  });
  connect(canvas_, &Canvas::editRequested, this, [this] {
    panels_->setCurrentWidget(inspector_);
    instruction_->setFocus();
    instruction_->selectAll();
  });
  connect(canvas_, &Canvas::viewChanged, this, [this] {
    views_->setCurrentIndex(static_cast<int>(canvas_->view()));
    if (canvas_->view() == View::State) panels_->setCurrentWidget(stateTab_);
    if (canvas_->view() == View::Code) panels_->setCurrentWidget(source_->parentWidget());
  });
  const std::pair<QWidget*, const char*> names[] = {
      {source_, "source"}, {instruction_, "instruction"}, {value_, "value"}, {kind_, "kind"}, {hue_, "hue"}, {light_, "lightness"},
      {palette_, "palette"}, {walkers_, "walkers"}, {details_, "details"}, {log_, "log"}, {breaks_, "breakpoints"},
      {sourceErrors_, "errors"}, {transport_, "transport"}, {ticks_, "ticks"}, {active_, "active"}, {server_, "server"},
      {faults_, "faults"}, {notice_, "notice"}, {panels_, "panels"}, {meaning_, "meaning"}, {search_, "search"}, {guide_, "guide"},
      {play_, "play"}, {connect_, "connect"}};
  for (const auto& [widget, name] : names) widget->setObjectName(QLatin1String(name));
  loaded();
  refresh();  // the worker may have published before the connections above existed
  canvas_->setFocus();
}

MainWindow::~MainWindow() = default;

// ---- Construction ------------------------------------------------------------------------

void MainWindow::buildCentre() {
  auto* centre = new QWidget;
  auto* across = new QHBoxLayout(centre);
  across->setContentsMargins(0, 0, 0, 0);
  across->setSpacing(0);
  auto* left = new QVBoxLayout;
  left->setSpacing(0);
  views_ = new QTabBar;
  views_->setDocumentMode(true);
  views_->setDrawBase(false);
  views_->setExpanding(false);
  views_->setAccessibleName(tr("Grid view"));
  canvas_ = new Canvas;
  for (int i = 0; i < 7; ++i) views_->addTab(viewName(static_cast<View>(i)));
  views_->setCurrentIndex(static_cast<int>(canvas_->view()));
  connect(views_, &QTabBar::currentChanged, this, [this](int i) { canvas_->setView(static_cast<View>(i)); });
  // The buttons never take focus, so the grid keeps its keys. The menus reach the same actions.
  const auto button = [this](const QString& label, const QString& tip, auto&& slot) {
    auto* b = new QToolButton;
    b->setText(label);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::NoFocus);
    b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    b->setIconSize(QSize(16, 12));
    connect(b, &QToolButton::clicked, this, std::forward<decltype(slot)>(slot));
    return b;
  };
  play_ = button(tr("Play"), tr("Run or pause (Space)"), [this] { toggleRun(); });
  connect_ = button(tr("Connect..."), tr("Connect to a running scsynth, or disconnect"), [this] {
    if (state_.connected) engine_->disconnectServer();
    else connectDialog();
  });
  play_->setMinimumWidth(play_->fontMetrics().horizontalAdvance(tr("Pause")) + 44);
  auto* top = new QHBoxLayout;
  top->setSpacing(4);
  top->setContentsMargins(4, 0, 0, 0);
  views_->setFixedHeight(kBarHeight);
  top->addWidget(views_);
  top->addStretch(1);
  top->addWidget(play_);
  auto* stepButton = button(tr("Step"), tr("Step one instruction (Return)"), [this] { step(); });
  auto* resetButton = button(tr("Reset"), tr("Reset to the start (R)"), [this] { reset(); });
  stepButton->setIcon(glyph(Glyph::Step, QColor(28, 28, 30)));
  resetButton->setIcon(glyph(Glyph::Reset, QColor(28, 28, 30)));
  top->addWidget(stepButton);
  top->addWidget(resetButton);
  top->addWidget(connect_);
  top->addSpacing(8);
  left->addLayout(top);
  left->addWidget(rule(false));
  left->addWidget(canvas_, 1);
  across->addLayout(left, 1);

  panels_ = new QTabWidget;
  panels_->setFixedWidth(372);
  panels_->setDocumentMode(true);
  panels_->setUsesScrollButtons(false);
  panels_->tabBar()->setFixedHeight(kBarHeight);
  buildInspector();
  buildState();
  auto* sourceTab = new QWidget;
  auto* sourceLayout = new QVBoxLayout(sourceTab);
  sourceLayout->setContentsMargins(0, 0, 0, 0);
  sourceErrors_ = new QLabel;
  sourceErrors_->setWordWrap(true);
  sourceErrors_->setMargin(6);
  sourceErrors_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
  sourceErrors_->hide();
  sourceLayout->addWidget(source_, 1);
  sourceLayout->addWidget(sourceErrors_);
  panels_->addTab(sourceTab, tr("Source"));
  buildReference();
  buildBreakpoints();
  log_ = new QPlainTextEdit;
  log_->setReadOnly(true);
  log_->setFont(fixedFont());
  log_->setMaximumBlockCount(5000);
  log_->setTabChangesFocus(true);
  log_->setAccessibleName(tr("Event log"));
  panels_->addTab(log_, tr("Log"));
  across->addWidget(rule(true));
  across->addWidget(panels_);
  setCentralWidget(centre);

  const auto add = [this](const char* name, int stretch = 0) {
    auto* l = new QLabel;
    l->setAccessibleName(tr(name));
    statusBar()->addWidget(l, stretch);
    return l;
  };
  // A mark whose shape follows the transport, then the items with hairlines between them.
  stateMark_ = new QLabel;
  stateMark_->setObjectName("stateMark");
  statusBar()->addWidget(stateMark_);
  const auto divider = [this] {
    QFrame* line = rule(true);
    line->setFixedHeight(12);
    statusBar()->addWidget(line);
  };
  transport_ = add("Transport");
  divider();
  ticks_ = add("Position");
  divider();
  active_ = add("Walkers");
  divider();
  server_ = add("Server");
  divider();
  faults_ = add("Faults");
  notice_ = add("Message", 1);
  statusBar()->setSizeGripEnabled(false);
}

void MainWindow::buildInspector() {
  inspector_ = new QWidget;
  auto* form = new QFormLayout(inspector_);
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  const auto spin = [](int high) {
    auto* s = new QSpinBox;
    s->setRange(0, high);
    return s;
  };
  position_ = new QLabel;
  form->addRow(position_);
  column_ = spin(kMaxDimension - 1);
  row_ = spin(kMaxDimension - 1);
  form->addRow(tr("&Column"), column_);
  form->addRow(tr("Ro&w"), row_);
  instruction_ = new QLineEdit;
  instruction_->setFont(fixedFont());
  form->addRow(tr("&Instruction"), instruction_);
  instruction_->setToolTip(tr("Return applies. %1 applies and moves to the next cell.").arg(QKeySequence(Qt::CTRL | Qt::Key_Return).toString(QKeySequence::NativeText)));
  names_ = new Completer(this);
  names_->popup()->setFont(fixedFont());
  instruction_->setCompleter(names_);
  // The popup hands Return straight to the field, past the event filter.
  connect(instruction_, &QLineEdit::returnPressed, this, [this] { commitCell(false); });
  connect(instruction_, &QLineEdit::textChanged, this, [this](const QString& typed) {
    if (!filling_) meaning_->setText(explain(typed));
  });
  value_ = new QLineEdit;
  value_->setFont(fixedFont());
  form->addRow(tr("&Value"), value_);
  kind_ = new QComboBox;
  kind_->addItems({tr("hue and lightness"), tr("grey"), tr("white"), tr("black")});
  form->addRow(tr("C&olour"), kind_);
  hue_ = spin(11);
  light_ = spin(2);
  form->addRow(tr("H&ue 0-11"), hue_);
  form->addRow(tr("&Lightness 0-2"), light_);
  auto* apply = new QPushButton(tr("&Apply to selection"));
  form->addRow(apply);
  meaning_ = new QLabel;
  meaning_->setWordWrap(true);
  meaning_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
  meaning_->setMinimumHeight(3 * meaning_->fontMetrics().lineSpacing());  // the palette below stays put
  form->addRow(tr("Meaning"), meaning_);
  fullText_ = new QLabel;
  fullText_->setFont(fixedFont());
  fullText_->setWordWrap(true);
  fullText_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
  form->addRow(tr("Running"), fullText_);

  palette_ = new QTableWidget(13, 3);
  palette_->setAccessibleName(tr("Palette, press Return to paint the selection"));
  palette_->setWhatsThis(tr("Click a colour to paint the selection. Hold Alt and drag over the grid to paint with the last colour."));
  palette_->horizontalHeader()->hide();
  palette_->verticalHeader()->hide();
  palette_->setShowGrid(false);
  palette_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  palette_->setSelectionMode(QAbstractItemView::SingleSelection);
  palette_->setTabKeyNavigation(false);
  palette_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  palette_->verticalHeader()->setMinimumSectionSize(16);
  palette_->verticalHeader()->setDefaultSectionSize(21);
  palette_->setItemDelegate(swatchDelegate(palette_));
  palette_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  for (int r = 0; r < 13; ++r)
    for (int c = 0; c < 3; ++c) {
      const auto colour = static_cast<uint8_t>(r * 3 + c);
      auto* item = new QTableWidgetItem(colour < 36 ? QStringLiteral("%1.%2").arg(r).arg(c) : colourName(colour));
      const QColor back = paletteColour(colour);
      item->setBackground(back);
      item->setForeground(qGray(back.rgb()) < 110 ? Qt::white : Qt::black);
      item->setTextAlignment(Qt::AlignCenter);
      item->setToolTip(colourName(colour));
      item->setData(Qt::AccessibleTextRole, colourName(colour));
      item->setData(Qt::UserRole, colour);
      palette_->setItem(r, c, item);
    }
  palette_->setMinimumHeight(13 * 21 + 4);
  form->addRow(palette_);
  panels_->addTab(inspector_, tr("Cell"));

  const auto go = [this] { if (!filling_) canvas_->setCursorCell({column_->value(), row_->value()}); };
  connect(column_, &QSpinBox::valueChanged, this, go);
  connect(row_, &QSpinBox::valueChanged, this, go);
  const auto enable = [this] {
    hue_->setEnabled(kind_->currentIndex() == 0);
    light_->setEnabled(kind_->currentIndex() == 0);
  };
  connect(kind_, &QComboBox::currentIndexChanged, this, enable);
  connect(apply, &QPushButton::clicked, this, &MainWindow::applyInspector);
  instruction_->installEventFilter(this);
  value_->installEventFilter(this);
  const auto choose = [this](QTableWidgetItem* item) { if (item) paint(static_cast<uint8_t>(item->data(Qt::UserRole).toInt())); };
  connect(palette_, &QTableWidget::itemClicked, this, choose);
  connect(palette_, &QTableWidget::itemActivated, this, [choose](QTableWidgetItem* item) {
    if (!(QApplication::mouseButtons() & Qt::LeftButton)) choose(item);
  });
}

void MainWindow::buildState() {
  stateTab_ = new QWidget;
  auto* layout = new QVBoxLayout(stateTab_);
  layout->setContentsMargins(0, 0, 0, 0);
  walkers_ = new QTableWidget(0, 4);
  walkers_->setHorizontalHeaderLabels({tr("ID"), tr("At"), tr("Head"), tr("State")});
  walkers_->verticalHeader()->hide();
  walkers_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  walkers_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  walkers_->setSelectionBehavior(QAbstractItemView::SelectRows);
  walkers_->setSelectionMode(QAbstractItemView::SingleSelection);
  walkers_->setTabKeyNavigation(false);
  walkers_->setAccessibleName(tr("Walkers"));
  details_ = new QPlainTextEdit;
  details_->setReadOnly(true);
  details_->setFont(fixedFont());
  details_->setTabChangesFocus(true);
  details_->setAccessibleName(tr("Selected walker"));
  layout->addWidget(walkers_, 1);
  layout->addWidget(details_, 2);
  panels_->addTab(stateTab_, tr("State"));
  connect(walkers_, &QTableWidget::currentCellChanged, this, [this](int row, int, int, int) {
    if (filling_ || row < 0 || walkers_->item(row, 0) == nullptr) return;
    selectedWalker_ = walkers_->item(row, 0)->text().toUInt();
    canvas_->setSelectedWalker(selectedWalker_);
    refreshState();
  });
  connect(panels_, &QTabWidget::currentChanged, this, [this] { refreshState(); });
}

void MainWindow::buildReference() {
  auto* tab = new QWidget;
  auto* layout = new QVBoxLayout(tab);
  layout->setContentsMargins(0, 6, 0, 0);
  search_ = new QLineEdit;
  search_->setPlaceholderText(tr("Search instructions and names"));
  search_->setAccessibleName(tr("Search the reference"));
  search_->setClearButtonEnabled(true);
  guide_ = new QTableWidget(0, 2);
  guide_->setAccessibleName(tr("Reference, press Return to use an entry in the current cell"));
  guide_->horizontalHeader()->hide();
  guide_->verticalHeader()->hide();
  guide_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
  guide_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
  guide_->setColumnWidth(0, 130);
  guide_->setShowGrid(false);
  guide_->setWordWrap(true);
  guide_->verticalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
  guide_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  guide_->setSelectionBehavior(QAbstractItemView::SelectRows);
  guide_->setSelectionMode(QAbstractItemView::SingleSelection);
  guide_->setTabKeyNavigation(false);
  guide_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  layout->addWidget(search_);
  layout->addWidget(guide_, 1);
  panels_->addTab(tab, tr("Help"));
  connect(search_, &QLineEdit::textChanged, this, &MainWindow::filterReference);
  connect(guide_, &QTableWidget::itemActivated, this, [this](QTableWidgetItem* item) { insertReference(item->row()); });
  filterReference({});
}

void MainWindow::filterReference(const QString& filter) {
  guide_->setRowCount(0);
  const auto& all = reference();
  // Named calls first, then expression names, then the single glyphs.
  std::vector<size_t> order;
  for (int group = 0; group < 3; ++group)
    for (size_t i = 0; i < all.size(); ++i)
      if ((!all[i].instruction ? 1 : all[i].usage.size() > 1 ? 0 : 2) == group) order.push_back(i);
  for (const size_t i : order) {
    const ReferenceEntry& e = all[i];
    if (!e.usage.contains(filter, Qt::CaseInsensitive) && !e.meaning.contains(filter, Qt::CaseInsensitive)) continue;
    const int row = guide_->rowCount();
    guide_->insertRow(row);
    QString usage = e.usage;
    auto* name = new QTableWidgetItem(usage.replace(QLatin1Char('('), QStringLiteral("\n(")));
    if (e.usage.size() < 16) name->setText(e.usage);
    name->setFont(fixedFont());
    name->setData(Qt::UserRole, static_cast<int>(i));
    guide_->setItem(row, 0, name);
    guide_->setItem(row, 1, new QTableWidgetItem(e.instruction ? e.meaning : tr("In expressions: %1").arg(e.meaning)));
  }
}

void MainWindow::insertReference(int row) {
  const ReferenceEntry& e = reference()[static_cast<size_t>(guide_->item(row, 0)->data(Qt::UserRole).toInt())];
  Q_EMIT canvas_->editRequested();
  if (e.instruction) instruction_->setText(e.insert);
  else {
    instruction_->setCursorPosition(static_cast<int>(instruction_->text().size()) - (instruction_->text().endsWith(QLatin1Char(')')) ? 1 : 0));
    instruction_->insert(e.insert);
  }
}

void MainWindow::buildBreakpoints() {
  auto* tab = new QWidget;
  auto* layout = new QVBoxLayout(tab);
  auto* help = new QLabel(tr("Pause before a fetch when every filled column matches. A condition is an expression such as n>4."));
  help->setWordWrap(true);
  layout->addWidget(help);
  breaks_ = new QTableWidget(0, 4);
  breaks_->setHorizontalHeaderLabels({tr("On"), tr("Cell x,y"), tr("Walker"), tr("Condition")});
  breaks_->verticalHeader()->hide();
  breaks_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
  breaks_->setAccessibleName(tr("Breakpoints"));
  breaks_->setTabKeyNavigation(false);
  layout->addWidget(breaks_, 1);
  auto* row = new QHBoxLayout;
  auto* add = new QPushButton(tr("Add"));
  auto* remove = new QPushButton(tr("Remove"));
  row->addWidget(add);
  row->addWidget(remove);
  layout->addLayout(row);
  panels_->addTab(tab, tr("Breaks"));
  connect(add, &QPushButton::clicked, this, [this] {
    addBreakpointRow();
    updateBreakpoints();
  });
  connect(remove, &QPushButton::clicked, this, [this] {
    if (breaks_->currentRow() >= 0) breaks_->removeRow(breaks_->currentRow());
    updateBreakpoints();
  });
  connect(breaks_, &QTableWidget::itemChanged, this, [this] { if (!filling_) updateBreakpoints(); });
}

void MainWindow::buildMenus() {
  const auto add = [this](QMenu* menu, const QString& name, auto&& slot, const QKeySequence& key = {}) {
    QAction* a = menu->addAction(name);
    if (!key.isEmpty()) a->setShortcut(key);
    connect(a, &QAction::triggered, this, std::forward<decltype(slot)>(slot));
    return a;
  };
  // Single-key shortcuts live in keyPressEvent so that text entry never triggers them. The menu
  // names them in parentheses.
  QMenu* file = menuBar()->addMenu(tr("&File"));
  add(file, tr("&New (N)"), [this] { newDocument(); }, QKeySequence::New);
  add(file, tr("&Open..."), [this] {
    if (document_->isModified() && !confirmDiscard()) return;
    const QString p = QFileDialog::getOpenFileName(this, tr("Open"), {}, tr("HELIX (*.hlx);;All files (*)"));
    if (!p.isEmpty()) openFile(p);
  }, QKeySequence::Open);
  // The pieces that come with HELIX, next to the SynthDef they play with.
  QMenu* examples = file->addMenu(tr("Open &example"));
  examples->setObjectName("examples");
  const QDir pieces(examplesDir());
  for (const QString& name : pieces.entryList({QStringLiteral("*.hlx")}, QDir::Files, QDir::Name)) {
    const QString path = pieces.filePath(name);
    QAction* a = examples->addAction(name);
    connect(a, &QAction::triggered, this, [this, path] {
      if (document_->isModified() && !confirmDiscard()) return;
      openFile(path);
    });
  }
  examples->setEnabled(!examples->isEmpty());
  recent_ = file->addMenu(tr("Open &recent"));
  recent_->setObjectName("recent");
  rebuildRecent();
  const auto saveAs = [this] {
    const QString p = QFileDialog::getSaveFileName(this, tr("Save as"), document_->path(), tr("HELIX (*.hlx)"));
    if (!p.isEmpty()) saveTo(p);
  };
  add(file, tr("&Save"), [this, saveAs] { document_->path().isEmpty() ? saveAs() : static_cast<void>(saveTo(document_->path())); }, QKeySequence::Save);
  add(file, tr("Save &as..."), saveAs, QKeySequence::SaveAs);
  add(file, tr("&Export current grid..."), [this] {
    const QString p = QFileDialog::getSaveFileName(this, tr("Export current grid"), {}, tr("HELIX (*.hlx)"));
    if (!p.isEmpty()) exportTo(p);
  });
  file->addSeparator();
  add(file, tr("&Quit"), [this] { close(); }, QKeySequence::Quit)->setMenuRole(QAction::QuitRole);

  // A focused text field handles these itself. Otherwise they act on the grid.
  QMenu* edit = menuBar()->addMenu(tr("&Edit"));
  const auto field = [] { return qobject_cast<QLineEdit*>(QApplication::focusWidget()); };
  add(edit, tr("&Undo"), [this, field] { if (auto* f = field()) f->undo(); else source_->undo(); document_->isCurrent(); }, QKeySequence::Undo);
  add(edit, tr("&Redo"), [this, field] { if (auto* f = field()) f->redo(); else source_->redo(); document_->isCurrent(); }, QKeySequence::Redo);
  edit->addSeparator();
  const auto copy = [this, field] {
    if (auto* f = field()) f->copy();
    else if (auto* t = qobject_cast<QPlainTextEdit*>(QApplication::focusWidget())) t->copy();
    else if (document_->program()) QApplication::clipboard()->setText(document_->copy(canvas_->selection()));
  };
  gridActions_ << add(edit, tr("Cu&t"), [this, field, copy] {
    if (auto* f = field()) f->cut();
    else if (source_->hasFocus()) source_->cut();
    else { copy(); clearSelection(); }
  }, QKeySequence::Cut);
  gridActions_ << add(edit, tr("&Copy"), copy, QKeySequence::Copy);
  gridActions_ << add(edit, tr("&Paste"), [this, field] {
    if (auto* f = field()) f->paste();
    else if (source_->hasFocus()) source_->paste();
    else document_->paste(canvas_->selection().topLeft(), QApplication::clipboard()->text());
  }, QKeySequence::Paste);
  gridActions_ << add(edit, tr("C&lear cells (Delete)"), [this] { clearSelection(); }) << nullptr;
  add(edit, tr("Select &all cells"), [this] { if (document_->program()) canvas_->select(QRect(0, 0, document_->program()->width, document_->program()->height)); });
  edit->addSeparator();
  gridActions_.prepend(nullptr);
  gridActions_.prepend(add(edit, tr("&Edit cell (F2)"), [this] { Q_EMIT canvas_->editRequested(); }));
  gridActions_ << add(edit, tr("&Walker at cursor... (W)"), [this] { walkerDialog(); });
  gridActions_ << add(edit, tr("Rotate anticlockwise (Q)"), [this] { rotateSelection(false); });
  gridActions_ << add(edit, tr("Rotate clockwise (E)"), [this] { rotateSelection(true); });
  edit->addSeparator();
  add(edit, tr("Piece &settings..."), [this] { pieceDialog(); }, QKeySequence(Qt::CTRL | Qt::Key_I));

  QMenu* view = menuBar()->addMenu(tr("&View"));
  for (int i = 0; i < 7; ++i) add(view, viewName(static_cast<View>(i)), [this, i] { canvas_->setView(static_cast<View>(i)); }, QKeySequence(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_1 + i)));
  view->addSeparator();
  add(view, tr("Next view (Tab)"), [this] { canvas_->setView(static_cast<View>((static_cast<int>(canvas_->view()) + 1) % 7)); });
  add(view, tr("Zoom &in (=)"), [this] { canvas_->zoom(1); });
  add(view, tr("Zoom &out (-)"), [this] { canvas_->zoom(-1); });
  add(view, tr("Zoom to &fit (0)"), [this] { canvas_->fit(); });
  view->addSeparator();
  add(view, tr("Show or &hide panels (H)"), [this] { panels_->setVisible(!panels_->isVisible()); });
  add(view, tr("Show or hide status &strip"), [this] { statusBar()->setVisible(!statusBar()->isVisible()); });
  QAction* trails = add(view, tr("&Trails"), [] {});
  trails->setCheckable(true);
  trails->setChecked(true);
  connect(trails, &QAction::toggled, canvas_, &Canvas::setTrails);
  add(view, tr("Clear recorded paths"), [this] { canvas_->clearPath(); });
  add(view, tr("Focus &grid"), [this] { canvas_->setFocus(); }, QKeySequence(Qt::Key_F6));

  QMenu* run = menuBar()->addMenu(tr("&Transport"));
  add(run, tr("&Run or pause (Space)"), [this] { toggleRun(); });
  add(run, tr("&Step one instruction (Return)"), [this] { step(); });
  add(run, tr("Complete the &timestamp (Shift+Return)"), [this] { stepTick(); });
  add(run, tr("Rese&t (R)"), [this] { reset(); });
  run->addSeparator();
  gridActions_ << add(run, tr("Toggle &breakpoint at cursor"), [this] { toggleBreakpoint(); }, QKeySequence(Qt::Key_F9));
  // The same actions on a right-click, so they act on the cell under the pointer.
  auto* gridMenu = new QMenu(this);
  gridMenu->setObjectName("gridMenu");
  for (QAction* a : gridActions_) a != nullptr ? gridMenu->addAction(a) : static_cast<void>(gridMenu->addSeparator());
  connect(canvas_, &Canvas::menuRequested, this, [this, gridMenu](const QPoint& where) {
    canvas_->setFocus();
    gridMenu->popup(where);
  });

  QMenu* server = menuBar()->addMenu(tr("&Server"));
  add(server, tr("&Connect..."), [this] { connectDialog(); });
  add(server, tr("&Disconnect"), [this] { engine_->disconnectServer(); });
}

// ---- Documents ---------------------------------------------------------------------------

void MainWindow::updateTitle() {
  const QString name = document_->path().isEmpty() ? tr("Untitled") : QFileInfo(document_->path()).fileName();
  setWindowTitle(name + (document_->isModified() ? QStringLiteral(" (unsaved)") : QString()) + QStringLiteral(" - HELIX"));
}

void MainWindow::loaded() {
  applied_ = document_->program() ? document_->program() : applied_;
  touched_ = needsReset_ = false;
  engine_->reset(applied_, ++serial_);
  selectedWalker_ = 1;
  canvas_->clearPath();
  canvas_->setSelectedWalker(1);
  canvas_->setProgram(document_->program());
  if (document_->program()) canvas_->setCursorCell({0, 0});
  canvas_->fit();
  log_->clear();
  updateTitle();
  onCompiled(document_->program() != nullptr);
}

void MainWindow::newDocument() {
  if (document_->isModified() && !confirmDiscard()) return;
  document_->setSource(QString::fromStdString(newDocumentSource(32, 32)), {});
  loaded();
}

bool MainWindow::openFile(const QString& path) {
  QString error;
  if (!document_->open(path, error)) {
    say(tr("Cannot open %1: %2").arg(path, error));
    return false;
  }
  loaded();
  noteRecent(path);
  return true;
}

bool MainWindow::saveTo(const QString& path) {
  QString error;
  const bool ok = document_->save(path, error);
  say(ok ? tr("Saved %1").arg(path) : tr("Cannot save %1: %2. The old file is unchanged.").arg(path, error));
  updateTitle();
  if (ok) noteRecent(path);
  return ok;
}

// ---- Recent files ------------------------------------------------------------------------

namespace {
constexpr int kMaxRecent = 8;
// One path a line, newest first. HELIX_CONFIG_DIR moves it, which the tests use.
QString recentPath() {
  const QString dir = qEnvironmentVariableIsSet("HELIX_CONFIG_DIR") ? qEnvironmentVariable("HELIX_CONFIG_DIR")
                                                                      : QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
  return dir.isEmpty() ? QString() : QDir(dir).filePath(QStringLiteral("recent.txt"));
}
}  // namespace

QStringList MainWindow::recentFiles() const {
  QFile f(recentPath());
  if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
  QStringList out;
  for (const QString& line : QString::fromUtf8(f.read(1 << 16)).split(QLatin1Char('\n'), Qt::SkipEmptyParts))
    if (out.size() < kMaxRecent && !out.contains(line) && QFileInfo(line).isFile()) out << line;
  return out;
}

void MainWindow::writeRecent(const QStringList& paths) {
  const QString where = recentPath();
  if (where.isEmpty() || !QDir().mkpath(QFileInfo(where).absolutePath())) return;
  QSaveFile f(where);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) return;
  f.write(paths.join(QLatin1Char('\n')).toUtf8());
  f.commit();  // a list that cannot be saved is not worth a message
  rebuildRecent();
}

void MainWindow::noteRecent(const QString& path) {
  const QString full = QFileInfo(path).absoluteFilePath();
  QStringList all = recentFiles();
  all.removeAll(full);
  all.prepend(full);
  writeRecent(all.mid(0, kMaxRecent));
}

void MainWindow::rebuildRecent() {
  recent_->clear();
  for (const QString& path : recentFiles()) {
    const QFileInfo info(path);
    QAction* a = recent_->addAction(QStringLiteral("%1  -  %2").arg(info.fileName(), QDir::toNativeSeparators(info.absolutePath())));
    a->setData(path);
    connect(a, &QAction::triggered, this, [this, path] {
      if (document_->isModified() && !confirmDiscard()) return;
      openFile(path);
    });
  }
  const bool any = !recent_->isEmpty();
  recent_->addSeparator();
  recent_->addAction(tr("Clear this list"), this, [this] { writeRecent({}); })->setEnabled(any);
  recent_->setEnabled(any);
}

void MainWindow::exportTo(const QString& path) {
  engine_->requestExport([this, path](const std::string& source, const std::vector<Diagnostic>& warnings) {
    QSaveFile f(path);
    f.setDirectWriteFallback(false);
    const QByteArray bytes = QByteArray::fromStdString(source);
    const bool ok = f.open(QIODevice::WriteOnly) && f.write(bytes) == bytes.size() && f.commit();
    QString message = ok ? tr("Exported %1").arg(path) : tr("Cannot export %1: %2").arg(path, f.errorString());
    for (const auto& w : warnings) message += QStringLiteral(". ") + QString::fromStdString(w.message);
    say(message);
  });
}

namespace {
// The one HELIX file being dragged, or nothing.
QString draggedPiece(const QMimeData* data) {
  if (data == nullptr || !data->hasUrls() || data->urls().size() != 1) return {};
  const QString path = data->urls().first().toLocalFile();
  return path.endsWith(QStringLiteral(".hlx"), Qt::CaseInsensitive) ? path : QString();
}
}  // namespace

void MainWindow::dragEnterEvent(QDragEnterEvent* e) {
  if (!draggedPiece(e->mimeData()).isEmpty()) e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* e) {
  const QString path = draggedPiece(e->mimeData());
  if (path.isEmpty()) return;
  e->acceptProposedAction();
  if (document_->isModified() && !confirmDiscard()) return;
  openFile(path);
}

void MainWindow::closeEvent(QCloseEvent* e) {
  if (document_->isModified() && !confirmDiscard()) e->ignore();
  else e->accept();
}

void MainWindow::onCompiled(bool ok) {
  QString errors;
  QList<QTextEdit::ExtraSelection> marks;
  std::set<int> lines;
  for (const Diagnostic& d : document_->diagnostics()) {
    if (errors.count(QLatin1Char('\n')) < 6) errors += QString::fromStdString(describe(d)) + QLatin1Char('\n');
    if (!d.span) continue;
    const QTextBlock block = source_->document()->findBlockByNumber(static_cast<int>(d.span->line) - 1);
    if (!block.isValid()) continue;
    lines.insert(static_cast<int>(d.span->line));
    QTextEdit::ExtraSelection mark;
    mark.cursor = QTextCursor(block);
    mark.format.setBackground(QColor(255, 226, 226));
    mark.format.setProperty(QTextFormat::FullWidthSelection, true);
    marks.push_back(mark);
  }
  source_->setExtraSelections(marks);
  static_cast<SourceEdit*>(source_)->setErrorLines(std::move(lines));
  sourceErrors_->setText(errors.trimmed());
  sourceErrors_->setVisible(!ok);
  if (ok) {
    const ProgramPtr& now = document_->program();
    if (now != applied_) {
      if (!touched_) {
        engine_->reset(now, ++serial_);
        applied_ = now;
        needsReset_ = false;
      } else if (Document::sameDeclarations(*applied_, *now)) {
        const auto changed = Document::changedCells(*applied_, *now);
        std::vector<LiveCell> cells;
        for (const auto& c : changed) cells.push_back({c.x, c.y, c.text});
        if (!cells.empty()) engine_->edit(std::move(cells));
        applied_ = now;
        needsReset_ = false;
      } else {
        needsReset_ = true;
        say(tr("Declarations changed. Reset (R) to run them."));
      }
    }
    canvas_->setProgram(now);
    names_->use(*now);
    if (breaks_->rowCount() != 0) updateBreakpoints();  // conditions may use a let
  }
  refreshInspector();
  refreshStrip();
}

// ---- Transport ---------------------------------------------------------------------------

bool MainWindow::running() const {
  return state_.transport == sc::Player::State::Playing || state_.transport == sc::Player::State::Draining;
}

bool MainWindow::ready() {
  document_->isCurrent();
  if (document_->program()) return true;
  say(tr("This document has never compiled, so there is nothing to run."));
  return false;
}

void MainWindow::toggleRun() {
  if (running()) {
    engine_->pause();
    return;
  }
  if (!ready()) return;
  touched_ = true;
  engine_->play();
}
void MainWindow::step() {
  if (!ready()) return;
  touched_ = true;
  engine_->stepInstruction();
}
void MainWindow::stepTick() {
  if (!ready()) return;
  touched_ = true;
  engine_->stepTimestamp();
}
void MainWindow::reset() {
  document_->isCurrent();
  if (!document_->program()) return;
  applied_ = document_->program();
  touched_ = needsReset_ = false;
  engine_->reset(applied_, ++serial_);
  canvas_->clearPath();
}

void MainWindow::connectDialog() {
  QDialog d(this);
  d.setWindowTitle(tr("Connect to scsynth"));
  auto* form = new QFormLayout(&d);
  auto* note = new QLabel(tr("HELIX uses a scsynth that you have already started on this computer. Loading a SynthDef replaces any "
                             "definition with the same name on that server, so use a dedicated test server or unique names.\n\n"
                             "HELIX creates one private group and never quits the server or frees other nodes."));
  note->setWordWrap(true);
  form->addRow(note);
  auto* port = new QSpinBox;
  port->setRange(1, 65535);
  port->setValue(57110);
  form->addRow(tr("Port on 127.0.0.1"), port);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  buttons->button(QDialogButtonBox::Ok)->setText(tr("Connect"));
  form->addRow(buttons);
  connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
  connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
  if (d.exec() != QDialog::Accepted) return;
  if (document_->path().isEmpty() && document_->program() && !document_->program()->instruments.empty()) {
    say(tr("Save the document first, SynthDef paths are relative to it."));
    return;
  }
  const QString directory = document_->path().isEmpty() ? QString() : QFileInfo(document_->path()).absolutePath();
  engine_->connectServer(static_cast<uint16_t>(port->value()), std::filesystem::path(directory.toStdU16String()));
}

// ---- Keyboard ----------------------------------------------------------------------------

bool MainWindow::eventFilter(QObject* watched, QEvent* e) {
  if (e->type() == QEvent::KeyPress && (watched == instruction_ || watched == value_)) {
    const int key = static_cast<QKeyEvent*>(e)->key();
    if (key == Qt::Key_Return || key == Qt::Key_Enter) {  // consumed, or it would go on to step the program
      commitCell(static_cast<QKeyEvent*>(e)->modifiers() & Qt::ControlModifier);
      return true;
    }
    if (key == Qt::Key_Escape) {  // the completion list takes its own Escape first
      canvas_->setFocus();
      refreshInspector();
      return true;
    }
  }
  return QMainWindow::eventFilter(watched, e);
}

void MainWindow::keyPressEvent(QKeyEvent* e) {
  if (isTextEntry(QApplication::focusWidget()) && isAncestorOf(QApplication::focusWidget())) {
    if (e->key() == Qt::Key_Escape) canvas_->setFocus();
    return;
  }
  const auto modifiers = e->modifiers() & ~Qt::KeypadModifier;
  if (modifiers != Qt::NoModifier && modifiers != Qt::ShiftModifier) {
    QMainWindow::keyPressEvent(e);
    return;
  }
  switch (e->key()) {
    case Qt::Key_Space: if (!e->isAutoRepeat()) toggleRun(); break;
    case Qt::Key_Return:
    case Qt::Key_Enter: modifiers == Qt::ShiftModifier ? stepTick() : step(); break;
    case Qt::Key_Equal:
    case Qt::Key_Plus: canvas_->zoom(1); break;
    case Qt::Key_Minus: canvas_->zoom(-1); break;
    case Qt::Key_0: canvas_->fit(); break;
    case Qt::Key_Left: canvas_->pan(-1, 0); break;
    case Qt::Key_Right: canvas_->pan(1, 0); break;
    case Qt::Key_Up: canvas_->pan(0, -1); break;
    case Qt::Key_Down: canvas_->pan(0, 1); break;
    case Qt::Key_Q: rotateSelection(false); break;
    case Qt::Key_E: rotateSelection(true); break;
    case Qt::Key_W: walkerDialog(); break;
    case Qt::Key_H: panels_->setVisible(!panels_->isVisible()); break;
    case Qt::Key_R: reset(); break;
    case Qt::Key_N: newDocument(); break;
    case Qt::Key_F2: Q_EMIT canvas_->editRequested(); break;
    case Qt::Key_Delete:
    case Qt::Key_Backspace: clearSelection(); break;
    default: QMainWindow::keyPressEvent(e);
  }
}

// ---- Editing -----------------------------------------------------------------------------

// A rejected instruction stays in the field to be corrected. Escape gives up.
void MainWindow::commitCell(bool onward) {
  if (!applyInspector()) return;
  canvas_->setFocus();
  if (!onward) return;
  const QPoint at = canvas_->cursorCell();
  const bool last = at.x() + 1 == document_->program()->width;
  canvas_->setCursorCell(last ? QPoint(0, (at.y() + 1) % document_->program()->height) : at + QPoint(1, 0));
  Q_EMIT canvas_->editRequested();
}

bool MainWindow::applyInspector() {
  if (!document_->program()) return false;
  const QString instruction = instruction_->text().trimmed(), value = value_->text().trimmed();
  static const char* names[] = {"", "grey", "white", "black"};
  const int kind = kind_->currentIndex();
  const std::string colour = kind == 0 ? std::to_string(hue_->value()) + "." + std::to_string(light_->value()) : names[kind];
  const std::string token = "[" + colour + "," + (value.isEmpty() ? std::string("0") : value.toStdString()) + "]" + instruction.toStdString();
  const CellCompile c = compileCell(*document_->program(), token);
  if (!c.ok) {
    say(QString::fromStdString(c.error.message));
    return false;
  }
  const OperandTuple* tuple = c.tuple ? &*c.tuple : c.cell.operand != 0 ? &document_->program()->pool[c.cell.operand] : nullptr;
  const std::string canonical = spellCell(c.cell, tuple);
  std::vector<CellText> cells;
  const QRect r = canvas_->selection();
  for (int y = r.top(); y <= r.bottom(); ++y)
    for (int x = r.left(); x <= r.right(); ++x) cells.push_back({x, y, canonical});
  return document_->setCells(cells);
}

void MainWindow::paint(uint8_t colour) {
  brush_ = colour;
  if (!document_->isCurrent()) {
    say(tr("Fix the source errors before editing the grid."));
    return;
  }
  const Program& p = *document_->program();
  std::vector<CellText> cells;
  const QRect r = canvas_->selection();
  for (int y = r.top(); y <= r.bottom(); ++y)
    for (int x = r.left(); x <= r.right(); ++x) {
      Cell c = p.grid.at(x, y);
      c.colour = colour;
      if (!cellAllowed(c)) {
        say(tr("White and black cells hold only a dot with value zero. Clear the cell first."));
        return;
      }
      cells.push_back({x, y, spellCell(c, c.operand == 0 ? nullptr : &p.pool[c.operand])});
    }
  document_->setCells(cells);
}

void MainWindow::clearSelection() {
  std::vector<CellText> cells;
  const QRect r = canvas_->selection();
  for (int y = r.top(); y <= r.bottom(); ++y)
    for (int x = r.left(); x <= r.right(); ++x) cells.push_back({x, y, "."});
  document_->setCells(cells);
}

void MainWindow::rotateSelection(bool clockwise) {
  QRect result;
  if (document_->rotate(canvas_->selection(), clockwise, result)) canvas_->select(result);
}

// Both dialogs write ordinary source lines, so comments and undo keep working.
void MainWindow::pieceDialog() {
  if (!document_->isCurrent()) {
    say(tr("Fix the source errors before changing the settings."));
    return;
  }
  const ProgramPtr p = document_->program();
  QDialog d(this);
  d.setWindowTitle(tr("Piece settings"));
  auto* form = new QFormLayout(&d);
  const auto whole = [](const char* name, int low, int high, int value) {
    auto* s = new QSpinBox;
    s->setObjectName(QLatin1String(name));
    s->setRange(low, high);
    s->setValue(value);
    return s;
  };
  const auto decimal = [](const char* name, double low, double high, double value) {
    auto* s = new QDoubleSpinBox;
    s->setObjectName(QLatin1String(name));
    s->setDecimals(3);
    s->setRange(low, high);
    s->setValue(value);
    return s;
  };
  auto* tempo = decimal("pieceTempo", 1, 999, p->milliBpm / 1000.0);
  auto* root = decimal("pieceRoot", 1, 20000, p->root);
  auto* seed = new QLineEdit(QString::number(p->seed));
  seed->setObjectName("pieceSeed");
  auto* width = whole("pieceWidth", 1, kMaxDimension, p->width);
  auto* height = whole("pieceHeight", 1, kMaxDimension, p->height);
  auto* edge = new QComboBox;
  edge->addItems({QStringLiteral("wrap"), QStringLiteral("wall")});
  edge->setCurrentIndex(static_cast<int>(p->boundary));
  auto* meeting = new QComboBox;
  for (int i = 0; i <= static_cast<int>(Collision::Mutate); ++i) meeting->addItem(text(collisionName(static_cast<Collision>(i))));
  meeting->setCurrentIndex(static_cast<int>(p->collision));
  form->addRow(tr("&Tempo, beats per minute"), tempo);
  form->addRow(tr("&Root, Hz"), root);
  form->addRow(tr("Random &seed"), seed);
  form->addRow(tr("&Columns"), width);
  form->addRow(tr("Ro&ws"), height);
  form->addRow(tr("Grid &edge"), edge);
  form->addRow(tr("When walkers &meet"), meeting);
  auto* note = new QLabel(tr("A smaller grid drops the cells to the right and below. Undo brings them back."));
  note->setWordWrap(true);
  form->addRow(note);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  form->addRow(buttons);
  connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, &d, [&] {
    std::vector<Document::Setting> changed;
    if (tempo->value() != p->milliBpm / 1000.0) changed.push_back({"bpm", QString::number(tempo->value(), 'g', 10).toStdString()});
    if (std::fabs(root->value() - p->root) > 0.0005) changed.push_back({"root", formatDecimal(root->value())});
    if (seed->text() != QString::number(p->seed)) changed.push_back({"seed", seed->text().trimmed().toStdString()});
    if (edge->currentIndex() != static_cast<int>(p->boundary)) changed.push_back({"boundary", edge->currentText().toStdString()});
    if (meeting->currentIndex() != static_cast<int>(p->collision)) changed.push_back({"collision", meeting->currentText().toStdString()});
    if (document_->configure(width->value(), height->value(), changed)) d.accept();
    else note->setText(notice_->text());  // the dialog stays open to be corrected
  });
  d.exec();
}

void MainWindow::walkerDialog() {
  if (!document_->isCurrent()) {
    say(tr("Fix the source errors before changing walkers."));
    return;
  }
  const ProgramPtr p = document_->program();
  const QPoint at = canvas_->cursorCell();
  const auto first = std::find_if(p->walkers.begin(), p->walkers.end(), [at](const WalkerDecl& w) { return w.x == at.x() && w.y == at.y(); });
  const bool fresh = first == p->walkers.end();
  const int index = fresh ? -1 : static_cast<int>(first - p->walkers.begin());
  WalkerDecl w;
  if (fresh) {
    const auto taken = [&](const std::string& name) { return std::any_of(p->walkers.begin(), p->walkers.end(), [&](const WalkerDecl& o) { return o.name == name; }); };
    for (int i = 0; w.name.empty() || taken(w.name); ++i) w.name = i < 26 ? std::string(1, static_cast<char>('A' + i)) : "W" + std::to_string(i + 1);
    w.mode = p->walkers.back().mode;
    w.instrument = p->walkers.back().instrument;
  } else {
    w = *first;
  }
  QDialog d(this);
  d.setWindowTitle(fresh ? tr("Add a walker") : tr("Change walker %1").arg(index + 1));
  auto* form = new QFormLayout(&d);
  auto* note = new QLabel(tr("Starts at column %1, row %2.").arg(at.x()).arg(at.y()));
  note->setWordWrap(true);
  form->addRow(note);
  auto* name = new QLineEdit(QString::fromStdString(w.name));
  name->setObjectName("walkerName");
  auto* heading = new QComboBox;
  heading->setObjectName("walkerHeading");
  static const char* headings[] = {"east", "south-east", "south", "south-west", "west", "north-west", "north", "north-east"};
  for (const char* h : headings) heading->addItem(tr(h));
  heading->setCurrentIndex(w.dir);
  auto* mode = new QComboBox;
  mode->addItems({tr("position in the grid (ABSOLUTE)"), tr("steps taken (RELATIVE)"), tr("instructions only (FREE)")});
  mode->setCurrentIndex(static_cast<int>(w.mode));
  auto* instrument = new QComboBox;
  instrument->addItem(tr("none"));
  for (const auto& i : p->instruments) instrument->addItem(QString::fromStdString(i.alias));
  instrument->setCurrentIndex(w.instrument + 1);
  form->addRow(tr("&Name"), name);
  form->addRow(tr("&Heading"), heading);
  form->addRow(tr("&Pitch follows"), mode);
  form->addRow(tr("&Instrument"), instrument);
  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
  buttons->button(QDialogButtonBox::Ok)->setText(fresh ? tr("Add") : tr("Change"));
  form->addRow(buttons);
  const auto finish = [&](bool ok) {
    if (ok) d.accept();
    else note->setText(notice_->text());
  };
  if (!fresh) {
    auto* remove = buttons->addButton(tr("Remove"), QDialogButtonBox::DestructiveRole);
    remove->setObjectName("walkerRemove");
    remove->setAutoDefault(false);
    connect(remove, &QPushButton::clicked, &d, [&] { finish(document_->removeWalker(index)); });
  }
  connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
  connect(buttons, &QDialogButtonBox::accepted, &d, [&] {
    w.name = name->text().trimmed().toStdString();
    w.x = at.x();
    w.y = at.y();
    w.dir = heading->currentIndex();
    w.mode = static_cast<Mode>(mode->currentIndex());
    w.instrument = instrument->currentIndex() - 1;
    finish(document_->setWalker(index, w));
  });
  d.exec();
}

void MainWindow::addBreakpointRow() {
  const QPoint c = canvas_->cursorCell();
  filling_ = true;
  const int r = breaks_->rowCount();
  breaks_->insertRow(r);
  auto* on = new QTableWidgetItem;
  on->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
  on->setCheckState(Qt::Checked);
  breaks_->setItem(r, 0, on);
  breaks_->setItem(r, 1, new QTableWidgetItem(QStringLiteral("%1,%2").arg(c.x()).arg(c.y())));
  breaks_->setItem(r, 2, new QTableWidgetItem);
  breaks_->setItem(r, 3, new QTableWidgetItem);
  filling_ = false;
}

void MainWindow::toggleBreakpoint() {
  const QPoint c = canvas_->cursorCell();
  const QString key = QStringLiteral("%1,%2").arg(c.x()).arg(c.y());
  for (int r = 0; r < breaks_->rowCount(); ++r)
    if (breaks_->item(r, 1)->text() == key && breaks_->item(r, 2)->text().isEmpty() && breaks_->item(r, 3)->text().isEmpty()) {
      breaks_->removeRow(r);
      updateBreakpoints();
      return;
    }
  addBreakpointRow();
  updateBreakpoints();
}

void MainWindow::updateBreakpoints() {
  std::vector<Breakpoint> all;
  std::set<std::pair<int, int>> cells;
  for (int r = 0; r < breaks_->rowCount(); ++r) {
    Breakpoint b;
    b.enabled = breaks_->item(r, 0)->checkState() == Qt::Checked;
    const QString at = breaks_->item(r, 1)->text().trimmed(), walker = breaks_->item(r, 2)->text().trimmed();
    b.condition = breaks_->item(r, 3)->text().trimmed().toStdString();
    bool ok = true;
    if (!at.isEmpty()) {
      const QStringList parts = at.split(QLatin1Char(','));
      bool okX = false, okY = false;
      const int x = parts.value(0).trimmed().toInt(&okX), y = parts.value(1).trimmed().toInt(&okY);
      ok = okX && okY && parts.size() == 2;
      b.at = Coordinate{x, y};
    }
    if (!walker.isEmpty()) {
      bool okWalker = false;
      b.walker = walker.toUInt(&okWalker);
      ok = ok && okWalker;
    }
    if (!b.condition.empty()) {
      const auto c = compileExpr(b.condition, document_->program() ? &document_->program()->lets : nullptr);
      if (!c.result) {
        say(tr("Breakpoint condition: %1").arg(QString::fromStdString(c.error.message)));
        ok = false;
      } else {
        b.condition = c.result->expanded;
      }
    }
    if (!ok || (!b.at && !b.walker && b.condition.empty())) continue;  // incomplete rows never match
    if (b.at && b.enabled) cells.insert({b.at->x, b.at->y});
    all.push_back(std::move(b));
  }
  canvas_->setBreakpoints(std::move(cells));
  engine_->setBreakpoints(std::move(all));
}

// ---- Refresh -----------------------------------------------------------------------------

void MainWindow::say(const QString& message) {
  notice_->setText(message);
  notice_->setToolTip(message);
  log_->appendPlainText(message);
}

void MainWindow::refresh() {
  const Activity activity = engine_->takeActivity();
  UiState s = engine_->state();
  if (s.programSerial == serial_) {
    canvas_->addPath(activity.path);
    state_ = std::move(s);
  } else {
    state_.connected = s.connected;
  }
  if (!activity.lines.empty()) {
    QString lines;
    for (const auto& l : activity.lines) lines += (lines.isEmpty() ? "" : "\n") + QString::fromStdString(l);
    log_->appendPlainText(lines);
  }
  if (!state_.machine) return;
  const bool begun = state_.machine->totals.instructions != 0 || state_.machine->published != 0;
  canvas_->setState(state_, begun);
  refreshStrip();
  refreshState();
  refreshInspector();
}

void MainWindow::refreshStrip() {
  if (!state_.machine) return;
  static const char* names[] = {"Stopped", "Playing", "Finishing", "Finished"};
  QString transport = QString::fromLatin1(names[static_cast<size_t>(state_.transport)]);
  if (state_.broke && !running()) transport = tr("Breakpoint");
  if (state_.machine->halt == Halt::Deadlock) transport = tr("Deadlock");
  if (state_.machine->halt == Halt::Limit) transport = tr("Limit reached");
  if (state_.machine->halt == Halt::Finished && !running()) transport = tr("Finished");
  if (needsReset_) transport += tr(", reset needed");
  transport_->setText(transport);
  const double beat = 1 + static_cast<double>(state_.audibleTick) / static_cast<double>(state_.program->ppqn);
  ticks_->setText(tr("beat %1, tick %2").arg(std::floor(beat * 10) / 10, 0, 'f', 1).arg(state_.audibleTick));
  ticks_->setToolTip(tr("Position being heard. Computed up to tick %1.").arg(state_.sentTick));
  play_->setText(running() ? tr("Pause") : tr("Play"));
  connect_->setText(state_.connected ? tr("Disconnect") : tr("Connect..."));
  // Shapes as well as colours: a triangle while playing, a diamond for a stop that needs
  // attention, a hollow square otherwise.
  const bool alert = (state_.broke && !running()) || state_.machine->halt == Halt::Deadlock || state_.machine->halt == Halt::Limit;
  const int look = running() ? 1 : alert ? 2 : 0, link = state_.connected ? 1 : 0;
  if (look != shownLook_) {
    shownLook_ = look;
    play_->setIcon(glyph(look == 1 ? Glyph::Pause : Glyph::Play, Qt::white));
    stateMark_->setPixmap(glyph(look == 1 ? Glyph::Play : look == 2 ? Glyph::Alert : Glyph::Stopped,
                                look == 1 ? QColor(22, 163, 74) : look == 2 ? QColor(217, 45, 32) : QColor(140, 140, 148), 10).pixmap(13, 10));
  }
  if (link != shownLink_) {
    shownLink_ = link;
    connect_->setIcon(glyph(link == 1 ? Glyph::Linked : Glyph::Unlinked, link == 1 ? QColor(22, 163, 74) : QColor(140, 140, 148)));
  }
  int active = 0;
  for (const Walker& w : state_.machine->walkers) active += w.status == Status::Active;
  active_->setText(tr("%n walker(s)", nullptr, active));
  server_->setText(state_.connected ? QString::fromStdString(state_.server) + (state_.late != 0 ? tr(", %1 late").arg(state_.late) : QString()) : tr("silent, no server"));
  faults_->setText(tr("%1 faults, %2 warnings").arg(state_.machine->totals.faults).arg(state_.machine->totals.warnings));
}

void MainWindow::refreshState() {
  if (!state_.machine || panels_->currentWidget() != stateTab_) return;
  const auto& all = state_.machine->walkers;
  filling_ = true;
  walkers_->setRowCount(static_cast<int>(all.size()));
  const Walker* chosen = nullptr;
  for (int r = 0; r < static_cast<int>(all.size()); ++r) {
    const Walker& w = all[static_cast<size_t>(r)];
    if (w.id == selectedWalker_) chosen = &w;
    const QString state = w.block != Block::None ? tr("waits: %1").arg(text(blockName(w.block))) : text(statusName(w.status));
    const QString columns[] = {QString::number(w.id), QStringLiteral("%1,%2").arg(w.x).arg(w.y), text(directionName(w.dir)), state};
    for (int c = 0; c < 4; ++c) {
      if (walkers_->item(r, c) == nullptr) walkers_->setItem(r, c, new QTableWidgetItem);
      if (walkers_->item(r, c)->text() != columns[c]) walkers_->item(r, c)->setText(columns[c]);
    }
    if (w.id == selectedWalker_ && walkers_->currentRow() != r) walkers_->setCurrentCell(r, 0);
  }
  filling_ = false;
  if (chosen == nullptr) {
    details_->setPlainText(tr("Select a walker."));
    return;
  }
  const Walker& w = *chosen;
  const Program& p = *state_.program;
  const bool absolute = w.mode == Mode::Absolute;
  const int64_t f = absolute ? w.x - p.originX + w.u : w.u, o = absolute ? p.originY - w.y + w.z : w.z;
  const auto hz = frequency(p.root, f, o);
  QStringList out;
  out << tr("next      %1%2").arg(canvas_->cellLabel(w.x, w.y), state_.nextWalker == w.id ? tr("  (about to fetch)") : QString());
  out << tr("tick      %1, wakes %2").arg(state_.machine->tick).arg(w.wake);
  out << tr("mode      %1").arg(text(modeName(w.mode)));
  out << tr("base      F%1 O%2").arg(w.x - p.originX).arg(p.originY - w.y);
  out << tr("effective F%1 O%2").arg(f).arg(o);
  out << tr("ratio     %1").arg(QString::fromStdString(ratioText(f, o)));
  out << tr("pitch     %1").arg(hz ? QString::number(*hz, 'f', 3) + tr(" Hz") : tr("outside 1-20000 Hz"));
  out << tr("commas    %1, drift %2 cents").arg(f / 12).arg(driftCents(f), 0, 'f', 2);
  out << tr("orient    %1, drift %2").arg(w.orientation > 0 ? "+1" : "-1", w.drift ? tr("on") : tr("off"));
  if (w.block == Block::Join) out << tr("waits for walker %1").arg(w.blockArgument);
  if (w.block == Block::Sync) out << tr("waits at barrier %1").arg(QString::fromStdString(p.barriers[w.blockArgument].name));
  if (w.block == Block::Receive) out << tr("waits for a message");
  if (w.block == Block::Move) out << tr("waits for an open cell, %1 step(s) left").arg(w.pendingSteps);
  out << tr("synth     %1").arg(w.instrument < 0 ? tr("none") : QString::fromStdString(p.instruments[static_cast<size_t>(w.instrument)].alias));
  out << tr("voices    %1 held, %2 on server").arg(w.held.size()).arg(state_.voices);
  out << tr("counts    n %1, s %2").arg(w.eventCount).arg(w.executed);
  QString stack;
  const size_t from = w.stack.size() > 32 ? w.stack.size() - 32 : 0;
  for (size_t i = from; i < w.stack.size(); ++i) stack += QStringLiteral(" %1").arg(w.stack[i]);
  out << tr("stack %1  %2%3").arg(w.stack.size()).arg(from != 0 ? tr("...") : QString(), stack);
  for (size_t i = 0; i < 16; i += 4)
    out << QStringLiteral("r%1  %2 %3 %4 %5").arg(i, -2).arg(w.registers[i]).arg(w.registers[i + 1]).arg(w.registers[i + 2]).arg(w.registers[i + 3]);
  const QString joined = out.join(QLatin1Char('\n'));
  if (details_->toPlainText() != joined) details_->setPlainText(joined);
}

void MainWindow::refreshInspector() {
  if (!document_->program()) return;
  const Program& p = *document_->program();
  const QPoint at = canvas_->cursorCell();
  const Cell& c = p.grid.at(at.x(), at.y());
  const QRect sel = canvas_->selection();
  position_->setText(sel.width() * sel.height() > 1 ? tr("%1 x %2 cells selected").arg(sel.width()).arg(sel.height()) : tr("One cell selected"));
  fullText_->setText(canvas_->cellLabel(at.x(), at.y()));
  // Leave fields alone while someone is typing in the inspector.
  const QWidget* focus = QApplication::focusWidget();
  const bool typing = isTextEntry(focus) && inspector_->isAncestorOf(focus);
  filling_ = true;
  column_->setMaximum(p.width - 1);
  row_->setMaximum(p.height - 1);
  if (focus != column_) column_->setValue(at.x());
  if (focus != row_) row_->setValue(at.y());
  if (!typing || focus == column_ || focus == row_) {
    meaning_->setText(text(opcodeInfo(c.opcode)->description) + tr(". Colour %1.").arg(colourName(c.colour)));
    instruction_->setText(QString::fromStdString(spellInstruction(c, c.operand == 0 ? nullptr : &p.pool[c.operand])));
    value_->setText(QString::number(c.value));
    kind_->setCurrentIndex(isChromatic(c.colour) ? 0 : c.colour - kGrey + 1);
    if (isChromatic(c.colour)) {
      hue_->setValue(hueOf(c.colour));
      light_->setValue(lightOf(c.colour));
    }
  }
  filling_ = false;
}

}  // namespace helix::editor
