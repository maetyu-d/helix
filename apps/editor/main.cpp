#include <QApplication>

#include "mainwindow.hpp"

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QApplication::setApplicationName(QStringLiteral("HELIX"));
  QApplication::setApplicationVersion(QStringLiteral("0.1.0"));
  helix::editor::MainWindow window;
  const QStringList args = QApplication::arguments();
  if (args.size() > 1) window.openFile(args.at(1));
  window.show();
  return QApplication::exec();
}
