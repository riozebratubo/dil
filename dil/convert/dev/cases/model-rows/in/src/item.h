#pragma once
#include <QString>

struct Item {
    QString title;
    int count = 0;
    bool done = false;
    double ratio = 0.5;
};
