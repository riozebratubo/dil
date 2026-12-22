// Step 6 of docs/GRAPHICS.md: the class behind `native element ChartView`.
#pragma once

#include "chartview.dil.h"   // ui::ChartViewBase, generated from chartview.dil

#include <vector>

class ChartView : public ui::ChartViewBase
{
public:
    void paint(dil::Painter& p) override;
    void setValues(const std::vector<double>& values) override;

private:
    std::vector<double> values_;
};
