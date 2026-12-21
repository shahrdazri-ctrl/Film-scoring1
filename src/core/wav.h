#pragma once

#include <string>
#include <vector>

namespace proto {

// Writes interleaved 16-bit PCM stereo RIFF/WAVE. Samples are clamped to
// [-1, 1] and rounded to nearest. Returns false if the file cannot be opened.
bool writeWavPcm16(const std::string& path, const std::vector<float>& left,
                   const std::vector<float>& right, int sampleRate);

// Writes 32-bit IEEE-float stereo WAV with a fact chunk. Used for analysis
// probes that need a noise floor far below 16-bit PCM (for example narrow-band
// reverb decay measurements).
bool writeWavFloat32(const std::string& path, const std::vector<float>& left,
                     const std::vector<float>& right, int sampleRate);

} // namespace proto
