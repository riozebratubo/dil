#include "backend.h"

Backend& Backend::instance() { static Backend b; return b; }

void Backend::reset()
{
    m_greeting = QStringLiteral("reset");
    m_count = 0;
    emit greetingChanged();
    emit countChanged();
}
