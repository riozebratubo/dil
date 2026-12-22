#include "util.h"
#include "dil_compat.h"

Util::Util(dil_compat::Object* parent) : dil_compat::Object(parent)
{
    dil_compat::connect((m_timer).timeout, this, &Util::tick);
    m_timer.setInterval(500);
    m_timer.start();
}

std::string Util::describe(const std::string& name, int n) const
{
    return dil_compat::arg(dil_compat::arg(std::string("%1 has %2"), name), n);
}

std::vector<std::string> Util::words(const std::string& text) const
{
    std::vector<std::string> out = dil_compat::split(dil_compat::trimmed(text), ' ', false);
    for (std::string& w : out)
        w = dil_compat::to_lower(w);
    return out;
}

void Util::tick()
{
    m_total += qBound(0, dil_compat::len(m_values), 10);
    dil_compat::insert(m_seen, "tick", m_total);
    if (dil_compat::contains(m_seen, "tick") && !dil_compat::is_empty(m_values))
        qDebug() << "total" << m_total;
    totalChanged();
    said("tick", m_total);
}
