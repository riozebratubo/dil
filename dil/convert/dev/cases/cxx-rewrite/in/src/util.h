#pragma once
#include <QList>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

class Util : public QObject {
    Q_OBJECT
    Q_PROPERTY(int total READ total NOTIFY totalChanged)
public:
    explicit Util(QObject* parent = nullptr);
    int total() const { return m_total; }
    Q_INVOKABLE QString describe(const QString& name, int n) const;
    QStringList words(const QString& text) const;
public slots:
    void tick();
signals:
    void totalChanged();
    void said(const QString& what, int count);
private:
    int m_total = 0;
    QMap<QString, int> m_seen;
    QList<int> m_values;
    QTimer m_timer;
};
