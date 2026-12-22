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

#include "core/FeedbackDetector.hpp"

#include <obs-module.h>

#include <QSettings>

#include <algorithm>
#include <cmath>

namespace {

// ===== Tunable feedback detector settings =====
// Change these values and rebuild to tune the detector.
constexpr size_t kMixIndex = 0;              ///< OBS program mix (Track 1, mix index 0)
constexpr size_t kFrameSize = 2048;          ///< Samples per analysis frame (43 ms at 48 kHz)
constexpr size_t kRingSize = 16384;          ///< Buffered mono samples (about 340 ms at 48 kHz)
constexpr size_t kBackgroundBins = 30;       ///< Local background window around the peak bin
constexpr size_t kPeakGuardBins = 3;         ///< Bins around the peak left out of the background
constexpr float kMinHz = 200.0f;             ///< Lowest frequency watched
constexpr float kMaxHz = 5000.0f;            ///< Highest frequency watched
constexpr float kMinStartDb = -42.0f;        ///< A tone candidate must be at least this loud
constexpr float kTriggerDb = -24.0f;         ///< The current frame must be at least this loud to trigger
constexpr float kMinRiseDb = 6.0f;           ///< Minimum growth since the first tracked frame
constexpr int kMinFrames = 6;                ///< Stable frames needed before trigger (about 0.25 s)
constexpr float kMinTonality = 6.0f;         ///< Peak magnitude vs local background (linear ratio)
constexpr float kFreqTolerancePct = 4.0f;    ///< Allowed tone drift between frames (%)
constexpr float kMinFreqToleranceHz = 50.0f; ///< Minimum allowed tone drift (Hz)
constexpr int kFeedbackCoolDownFrames = 50;  ///< Ignore new triggers for this many frames after a detection (~500 ms at 100 ms timer)

constexpr uint64_t kRingMask = kRingSize - 1;
static_assert((kRingSize & kRingMask) == 0, "ring buffer size must be a power of two");
static_assert(kRingSize >= kFrameSize * 2, "ring buffer must hold at least two frames");
constexpr double kTwoPi = 6.28318530717958647692;

} // namespace

FeedbackDetector::FeedbackDetector()
    : ring_(kRingSize, 0.0f)
    , frame_(kFrameSize, 0.0f)
    , fft_(kFrameSize)
    , roots_(kFrameSize / 2)
    , window_(kFrameSize)
    , magnitude_(kFrameSize / 2) {
    for (size_t i = 0; i < kFrameSize; ++i) {
        window_[i] = static_cast<float>(0.5 * (1.0 - std::cos(kTwoPi * i / (kFrameSize - 1))));
    }
    for (size_t i = 0; i < kFrameSize / 2; ++i) {
        const double angle = -kTwoPi * i / kFrameSize;
        roots_[i] = {static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle))};
    }
}

FeedbackDetector::~FeedbackDetector() {
    stop();
}

bool FeedbackDetector::start() {
    if (running_) {
        return true;
    }
    audio_t* audio = obs_get_audio();
    if (!audio) {
        blog(LOG_WARNING, "[FeedbackDetector] OBS main audio is not available");
        return false;
    }
    sampleRate_ = audio_output_get_sample_rate(audio);
    if (sampleRate_ == 0) {
        sampleRate_ = 48000;
    }

    debugLog_ = QSettings("VDO.Ninja", "Studio").value(kSettingFeedbackGuardDebug, false).toBool();
    std::fill(ring_.begin(), ring_.end(), 0.0f);
    writeIndex_.store(0, std::memory_order_relaxed);
    readIndex_ = 0;
    frameFill_ = 0;
    candidateFrames_ = 0;

    // Mono float samples keep the analysis and the FFT simple.
    struct audio_convert_info conversion = {};
    conversion.format = AUDIO_FORMAT_FLOAT_PLANAR;
    conversion.speakers = SPEAKERS_MONO;
    conversion.samples_per_sec = sampleRate_;
    conversion.allow_clipping = false;
    obs_add_raw_audio_callback(kMixIndex, &conversion, &FeedbackDetector::audioCallback, this);
    running_ = true;
    blog(LOG_DEBUG, "[FeedbackDetector] watching OBS program audio at %u Hz", sampleRate_);
    return true;
}

void FeedbackDetector::stop() {
    if (!running_) {
        return;
    }
    running_ = false;
    obs_remove_raw_audio_callback(kMixIndex, &FeedbackDetector::audioCallback, this);
    blog(LOG_DEBUG, "[FeedbackDetector] stopped watching OBS program audio");
}

void FeedbackDetector::audioCallback(void* param, size_t /*mixIdx*/, struct audio_data* data) {
    auto* self = static_cast<FeedbackDetector*>(param);
    if (!self || !data || !data->data[0] || data->frames == 0) {
        return;
    }
    self->writeAudio(reinterpret_cast<const float*>(data->data[0]), data->frames);
}

void FeedbackDetector::writeAudio(const float* mono, uint32_t frames) {
    uint64_t write = writeIndex_.load(std::memory_order_relaxed);
    for (uint32_t i = 0; i < frames; ++i) {
        ring_[static_cast<size_t>(write & kRingMask)] = mono[i];
        ++write;
    }
    writeIndex_.store(write, std::memory_order_release);
}

bool FeedbackDetector::poll(uint32_t& outHz, float& outPeakDb, float& outRiseDb) {
    if (!running_) {
        return false;
    }
    const uint64_t write = writeIndex_.load(std::memory_order_acquire);
    if (write - readIndex_ > kRingSize) {
        // The UI thread fell behind: skip the oldest samples.
        readIndex_ = write - kRingSize;
        frameFill_ = 0;
    }
    while (readIndex_ < write) {
        frame_[frameFill_++] = ring_[static_cast<size_t>(readIndex_ & kRingMask)];
        ++readIndex_;
        if (frameFill_ == kFrameSize) {
            frameFill_ = 0;
            if (analyzeFrame(outHz, outPeakDb, outRiseDb)) {
                return true;
            }
        }
    }
    return false;
}

void FeedbackDetector::fft() {
    const size_t n = kFrameSize;
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(fft_[i], fft_[j]);
        }
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const size_t half = len >> 1;
        const size_t step = n / len;
        for (size_t start = 0; start < n; start += len) {
            for (size_t j = 0; j < half; ++j) {
                const std::complex<float> u = fft_[start + j];
                const std::complex<float> v = fft_[start + j + half] * roots_[j * step];
                fft_[start + j] = u + v;
                fft_[start + j + half] = u - v;
            }
        }
    }
}

float FeedbackDetector::calculateTonality(size_t peakBin, size_t minBin, size_t maxBin, float peakMag) {
    const size_t bgStart = peakBin > kBackgroundBins ? peakBin - kBackgroundBins : minBin;
    const size_t bgEnd = std::min(maxBin, peakBin + kBackgroundBins);
    float backgroundSum = 0.0f;
    int backgroundCount = 0;
    for (size_t k = bgStart; k <= bgEnd; ++k) {
        if (k + kPeakGuardBins >= peakBin && k <= peakBin + kPeakGuardBins) {
            continue;
        }
        backgroundSum += magnitude_[k];
        ++backgroundCount;
    }
    const float background = backgroundCount > 0
                                 ? backgroundSum / static_cast<float>(backgroundCount)
                                 : 0.0f;
    return peakMag / (background + 1e-9f);
}

bool FeedbackDetector::evaluateCandidateTone(float peakHz, float peakDb, float tonality,
                                            uint32_t& outHz, float& outPeakDb, float& outRiseDb) {
    const bool isTone = peakDb >= kMinStartDb && tonality >= kMinTonality;
    if (!isTone) {
        candidateFrames_ = 0;
        return false;
    }

    const float toleranceHz =
        std::max(kMinFreqToleranceHz, candidateHz_ * kFreqTolerancePct / 100.0f);
    if (candidateFrames_ > 0 && std::fabs(peakHz - candidateHz_) <= toleranceHz) {
        ++candidateFrames_;
        candidatePeakDb_ = std::max(candidatePeakDb_, peakDb);
    } else {
        candidateFrames_ = 1;
        candidateHz_ = peakHz;
        candidateStartDb_ = peakDb;
        candidatePeakDb_ = peakDb;
    }

    const float riseDb = candidatePeakDb_ - candidateStartDb_;
    const bool growing = riseDb >= kMinRiseDb;
    const bool loudNow = peakDb >= kTriggerDb;
    const bool stillHigh = peakDb >= candidatePeakDb_ - 3.0f;
    if (debugLog_ && candidateFrames_ % 5 == 0) {
        blog(LOG_INFO, "[FeedbackDetector] candidate %.0f Hz frames=%d peak=%.1f dB rise=%.1f dB tonality=%.1f",
             candidateHz_, candidateFrames_, peakDb, riseDb, tonality);
    }
    if (candidateFrames_ >= kMinFrames && growing && loudNow && stillHigh) {
        outHz = static_cast<uint32_t>(candidateHz_ + 0.5f);
        outPeakDb = peakDb;
        outRiseDb = riseDb;
        candidateFrames_ = 0;
        coolDownFrames_ = kFeedbackCoolDownFrames;
        return true;
    }
    return false;
}

bool FeedbackDetector::analyzeFrame(uint32_t& outHz, float& outPeakDb, float& outRiseDb) {
    if (coolDownFrames_ > 0) {
        --coolDownFrames_;
        candidateFrames_ = 0;
        return false;
    }

    for (size_t i = 0; i < kFrameSize; ++i) {
        fft_[i] = {frame_[i] * window_[i], 0.0f};
    }
    fft();

    const size_t bins = kFrameSize / 2;
    const size_t minBin =
        std::max<size_t>(1, static_cast<size_t>(kMinHz * kFrameSize / sampleRate_));
    const size_t maxBin = std::min<size_t>(
        bins - 1, static_cast<size_t>(kMaxHz * kFrameSize / sampleRate_));

    size_t peakBin = minBin;
    float peakMag = 0.0f;
    for (size_t k = minBin; k <= maxBin; ++k) {
        const float mag = std::abs(fft_[k]);
        magnitude_[k] = mag;
        if (mag > peakMag) {
            peakMag = mag;
            peakBin = k;
        }
    }
    if (peakMag <= 0.0f) {
        candidateFrames_ = 0;
        return false;
    }

    const float tonality = calculateTonality(peakBin, minBin, maxBin, peakMag);

    // Hann window: a single tone of amplitude A gives |X[k]| = A * N / 4.
    const float amplitude = 4.0f * peakMag / static_cast<float>(kFrameSize);
    const float peakDb = 20.0f * std::log10(std::max(amplitude, 1e-7f));
    const float peakHz = static_cast<float>(peakBin) * static_cast<float>(sampleRate_) /
                         static_cast<float>(kFrameSize);

    return evaluateCandidateTone(peakHz, peakDb, tonality, outHz, outPeakDb, outRiseDb);
}
