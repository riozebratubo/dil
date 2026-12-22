#pragma once
#include <QObject>
#include <QString>

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString greeting READ greeting NOTIFY greetingChanged)
    Q_PROPERTY(int count READ count WRITE setCount NOTIFY countChanged)
public:
    static Backend& instance();
    QString greeting() const { return m_greeting; }
    int count() const { return m_count; }
    void setCount(int c) { if (c != m_count) { m_count = c; emit countChanged(); } }
    Q_INVOKABLE int add(int a, int b) const { return a + b; }
    Q_INVOKABLE void reset();
signals:
    void greetingChanged();
    void countChanged();
private:
    Backend() = default;
    QString m_greeting = QStringLiteral("hello");
    int m_count = 0;
};
