#include "core/tuning.h"

#include "core/dsp_util.h"

#include <cmath>

namespace proto {

namespace {

// Cents relative to C within one octave, with A (pitch class 9) anchored.
// Quarter-comma meantone: pure major third (386.314 cents) and fifth
// (696.578 cents). Five-limit just: 5-limit ratios 1/1, 16/15, 9/8, 6/5,
// 5/4, 4/3, 45/32, 3/2, 8/5, 5/3, 16/9, 15/8.
constexpr double kMeantoneCents[12] = {
    0.0, 76.049, 193.157, 310.265, 386.314, 503.422,
    579.471, 696.578, 772.627, 889.735, 1006.843, 1082.892,
};
constexpr double kJustCents[12] = {
    0.0, 111.731, 203.910, 315.641, 386.314, 498.045,
    590.224, 701.955, 813.686, 884.359, 996.090, 1088.269,
};

const double* tableCents(TuningTable table) {
    switch (table) {
    case TuningTable::QuarterCommaMeantone:
        return kMeantoneCents;
    case TuningTable::FiveLimitJust:
        return kJustCents;
    case TuningTable::TwelveTet:
    default:
        return nullptr;
    }
}

} // namespace

const char* tuningTableName(TuningTable table) {
    switch (table) {
    case TuningTable::QuarterCommaMeantone:
        return "Quarter-comma meantone";
    case TuningTable::FiveLimitJust:
        return "Five-limit just";
    case TuningTable::TwelveTet:
    default:
        return "12-TET";
    }
}

double tuningCentsOffset(TuningTable table, int midi) {
    const double* cents = tableCents(table);
    if (cents == nullptr) {
        return 0.0;
    }
    const int pc = ((midi % 12) + 12) % 12;
    // Interval above the table's A within the octave above A, compared with
    // the 12-TET interval above A for the same pitch class. Anchoring at A
    // makes A (pc 9) an exact zero offset and keeps A4 = 440 Hz.
    const double tableAboveA = cents[pc] + (pc < 9 ? 1200.0 : 0.0) - cents[9];
    const int semitonesAboveA = (pc - 9 + 12) % 12;
    return tableAboveA - 100.0 * static_cast<double>(semitonesAboveA);
}

double tuningRatio(TuningTable table, int midi) {
    const double cents = tuningCentsOffset(table, midi);
    if (cents == 0.0) {
        return 1.0;
    }
    return std::exp2(cents / 1200.0);
}

double tuningFrequencyHz(TuningTable table, int midi) {
    return midiToHz(static_cast<double>(midi)) * tuningRatio(table, midi);
}

} // namespace proto
