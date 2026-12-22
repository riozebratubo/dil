#include "gauge.h"

Gauge::Gauge(QQuickItem* parent) : QQuickPaintedItem(parent) {}

void Gauge::paint(QPainter* painter)
{
    painter->drawLine(0, 0, width(), height());
}

void Gauge::reset() { setValue(0); }
