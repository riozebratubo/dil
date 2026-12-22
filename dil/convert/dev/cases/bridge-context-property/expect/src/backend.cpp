#include "dil_compat.h"
#include "backend.h"

Backend& Backend::instance() { static Backend b; return b; }

void Backend::reset()
{
    m_greeting = std::string("reset");
    m_count = 0;
    greetingChanged();
    countChanged();
}
