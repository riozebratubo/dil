#include <QGuiApplication>
#include <QQmlApplicationEngine>

int main(int argc, char* argv[])
{
    QGuiApplication app(argc, argv);
    app.setApplicationName("demo");
    app.setApplicationDisplayName("Demo App");
    QQmlApplicationEngine engine;
    engine.loadFromModule("demo", "Main");
    return app.exec();
}
