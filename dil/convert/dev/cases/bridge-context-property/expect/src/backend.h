#pragma once
#include "dil_compat.h"
// convert: #include <QString> (covered by dil_compat.h)

class Backend : public dil_compat::Object {
    
    
    
public:
    static Backend& instance();
    std::string greeting() const { return m_greeting; }
    int count() const { return m_count; }
    void setCount(int c) { if (c != m_count) { m_count = c; countChanged(); } }
    int add(int a, int b) const { return a + b; }
    void reset();
public:
    dil_compat::Signal<> greetingChanged;
    dil_compat::Signal<> countChanged;
private:
    Backend() = default;
    std::string m_greeting = std::string("hello");
    int m_count = 0;
};
