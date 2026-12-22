#include "util.h"
#include <QDebug>

Util::Util(QObject* parent) : QObject(parent)
{
    connect(&m_timer, &QTimer::timeout, this, &Util::tick);
    m_timer.setInterval(500);
    m_timer.start();
}

QString Util::describe(const QString& name, int n) const
{
    return QStringLiteral("%1 has %2").arg(name).arg(n);
}

QStringList Util::words(const QString& text) const
{
    QStringList out = text.trimmed().split(' ', Qt::SkipEmptyParts);
    for (QString& w : out)
        w = w.toLower();
    return out;
}

void Util::tick()
{
    m_total += qBound(0, m_values.size(), 10);
    m_seen.insert("tick", m_total);
    if (m_seen.contains("tick") && !m_values.isEmpty())
        qDebug() << "total" << m_total;
    emit totalChanged();
    emit said("tick", m_total);
}
