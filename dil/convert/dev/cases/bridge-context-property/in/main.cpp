#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include "src/backend.h"

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    app.setApplicationName("demo");
    app.setApplicationDisplayName("Demo App");
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("Backend", &Backend::instance());
    engine.loadFromModule("demo", "Main");
    return app.exec();
}
