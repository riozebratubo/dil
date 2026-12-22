#include <QQmlEngine>
#include "gauge.h"

void registerTypes()
{
    qmlRegisterType<Gauge>("Demo", 1, 0, "Gauge");
}
