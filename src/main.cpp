// main.cpp
#include <QGuiApplication>
#include <QQmlContext>
#include <QQuickWindow>
#include <QtQml/QQmlApplicationEngine>
#include <clocale>

int main(int argc, char *argv[]) {
  QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
  QGuiApplication app(argc, argv);
  std::setlocale(LC_NUMERIC, "C");
  QCoreApplication::setOrganizationName("Zabriskie");
  QQmlApplicationEngine engine;

  engine.loadFromModule("VideoCropper", "Main");
  QObject *root = engine.rootObjects().first();
  if (!root) {
    return -1;
  }

  return app.exec();
}
