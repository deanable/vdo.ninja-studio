/*
VDO.Ninja Studio
Copyright (C) 2025 Wednesday Solutions <hello@wednesday.is>

This program is free software; you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation; either version 2 of the License, or
(at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License along
with this program.  If not, see <https://www.gnu.org/licenses/>.
*/

#pragma once

#include <obs.h>

#include <atomic>
#include <complex>
#include <cstdint>
#include <vector>

/// Registry value names (HKCU\Software\VDO.Ninja\Studio) for the test switches.
inline constexpr const char* kSettingFeedbackGuardEnabled = "feedbackGuardEnabled";
inline constexpr const char* kSettingFeedbackGuardDebug = "feedbackGuardDebug";

/// @brief Detects a growing narrow-band tone in the OBS program audio mix.
///
/// Used while Return Feed is on. The detector taps the OBS program mix
/// (Track 1) with obs_add_raw_audio_callback, buffers mono samples on the
/// audio thread and runs a small FFT in poll() on the OBS UI thread. A
/// trigger is a tone that stays near one frequency, stands out from the local
/// background and grows in level over several frames. That pattern is typical
/// of acoustic feedback (howling).
///
/// Tuning constants are at the top of FeedbackDetector.cpp.
class FeedbackDetector {
public:
    FeedbackDetector();
    ~FeedbackDetector();

    FeedbackDetector(const FeedbackDetector&) = delete;
    FeedbackDetector& operator=(const FeedbackDetector&) = delete;

    /// @brief Start watching the OBS program mix.
    /// @return false when OBS audio is not ready
    bool start();

    /// @brief Stop watching and disconnect the audio callback.
    void stop();

    /// @brief True while the detector is connected to the program mix.
    bool isRunning() const { return running_; }

    /// @brief Analyze buffered audio. Call from a UI timer (about 100 ms).
    /// @param outHz Tone frequency in Hz
    /// @param outPeakDb Peak level in dBFS
    /// @param outRiseDb Rise since the tone was first tracked, in dB
    /// @return true once when a growing narrow-band tone is found
    bool poll(uint32_t& outHz, float& outPeakDb, float& outRiseDb);

private:
    static void audioCallback(void* param, size_t mixIdx, struct audio_data* data);
    void writeAudio(const float* mono, uint32_t frames);
    bool analyzeFrame(uint32_t& outHz, float& outPeakDb, float& outRiseDb);
    void fft();
    float calculateTonality(size_t peakBin, size_t minBin, size_t maxBin, float peakMag);
    bool evaluateCandidateTone(float peakHz, float peakDb, float tonality,
                               uint32_t& outHz, float& outPeakDb, float& outRiseDb);

    bool running_ = false;
    uint32_t sampleRate_ = 48000;

    // Producer (OBS audio thread) -> consumer (OBS UI thread) ring buffer.
    std::vector<float> ring_;
    std::atomic<uint64_t> writeIndex_{0};
    uint64_t readIndex_ = 0;

    // Analysis buffers, UI thread only.
    std::vector<float> frame_;
    size_t frameFill_ = 0;
    std::vector<std::complex<float>> fft_;
    std::vector<std::complex<float>> roots_;
    std::vector<float> window_;
    std::vector<float> magnitude_;

    // Current tone candidate, UI thread only.
    int candidateFrames_ = 0;
    float candidateHz_ = 0.0f;
    float candidateStartDb_ = 0.0f;
    float candidatePeakDb_ = 0.0f;

    // Cooldown after a feedback trigger, to avoid false positives from sustained tones.
    int coolDownFrames_ = 0;

    // Log candidate tones while tuning (set from the registry in start()).
    bool debugLog_ = false;
};
