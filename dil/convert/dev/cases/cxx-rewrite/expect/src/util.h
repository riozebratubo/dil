#pragma once
#include "dil_compat.h"
// convert: #include <QMap> (covered by dil_compat.h)
// convert: #include <QObject> (covered by dil_compat.h)
// convert: #include <QString> (covered by dil_compat.h)
// convert: #include <QStringList> (covered by dil_compat.h)
// convert: #include <QTimer> (covered by dil_compat.h)

class Util : public dil_compat::Object {
    
    
public:
    explicit Util(dil_compat::Object* parent = nullptr);
    int total() const { return m_total; }
    std::string describe(const std::string& name, int n) const;
    std::vector<std::string> words(const std::string& text) const;
public :
    void tick();
public:
    dil_compat::Signal<> totalChanged;
    dil_compat::Signal<std::string, int> said;
private:
    int m_total = 0;
    dil_compat::Map<std::string, int> m_seen;
    std::vector<int> m_values;
    dil_compat::Timer m_timer;
};
