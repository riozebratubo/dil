#pragma once
#include <QPainter>
#include <QQuickPaintedItem>

class Gauge : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(double value READ value WRITE setValue NOTIFY valueChanged)
    Q_PROPERTY(bool showTicks READ showTicks WRITE setShowTicks)
public:
    explicit Gauge(QQuickItem* parent = nullptr);
    void paint(QPainter* painter) override;
    double value() const { return m_value; }
    void setValue(double v) { m_value = v; emit valueChanged(); update(); }
    bool showTicks() const { return m_ticks; }
    void setShowTicks(bool t) { m_ticks = t; update(); }
    Q_INVOKABLE void reset();
signals:
    void valueChanged();
private:
    double m_value = 0;
    bool m_ticks = false;
};
