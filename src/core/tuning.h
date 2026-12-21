#pragma once

#include <cstdint>

namespace proto {

// Microtuning tables. A4 (MIDI 69, pitch class 9) is anchored at 440 Hz in
// every table; all other notes keep the table's interval structure.
enum class TuningTable : int {
    TwelveTet = 0,
    QuarterCommaMeantone = 1,
    FiveLimitJust = 2,
};

inline constexpr int kTuningTableCount = 3;

// Human-readable table name ("12-TET", "Quarter-comma meantone",
// "Five-limit just"). Out-of-range values fall back to "12-TET".
const char* tuningTableName(TuningTable table);

// Cents offset relative to 12-TET for a MIDI note. A (pitch class 9) is
// always 0, so A4 stays at 440 Hz. Periodic in midi for any int value.
// Out-of-range table values fall back to 12-TET (0 cents).
double tuningCentsOffset(TuningTable table, int midi);

// Frequency multiplier relative to 12-TET: 2^(cents / 1200).
double tuningRatio(TuningTable table, int midi);

// Tuned note frequency: midiToHz(midi) * tuningRatio(table, midi).
double tuningFrequencyHz(TuningTable table, int midi);

} // namespace proto
