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

#include "core/GuestRecorder.hpp"

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <util/config-file.h>
#include <util/platform.h>

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QString>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>

struct GuestRecorder::Recording {
    std::string streamId;
    std::string label;
    std::string path;
    obs_weak_source_t* weakSource = nullptr;
    obs_view_t* view = nullptr;
    video_t* video = nullptr;
    audio_t* audio = nullptr;
    obs_output_t* output = nullptr;
    bool showingInc = false;
    std::atomic<bool> closing{false};
    // Stop state. Only the OBS UI thread reads and writes these.
    bool stopRequested = false;
    uint64_t stopRequestedNs = 0;
    bool forceStopSent = false;
    uint64_t forceStopSentNs = 0;
    bool slowLogged = false;
};

namespace {

constexpr uint32_t kMaxIsoWidth = 3840;
constexpr uint32_t kMaxIsoHeight = 2160;
// Give OBS time to finish a normal stop before we force it.
constexpr uint64_t kForceStopAfterNs = 1000ULL * 1000 * 1000;
// After a forced stop, log once if the output is still active.
constexpr uint64_t kSlowStopWarnAfterNs = 3000ULL * 1000 * 1000;
std::atomic<uint32_t> g_outputCounter{0};

QString safeFileName(const std::string& label) {
    QString text = QString::fromStdString(label).trimmed();
    if (text.isEmpty()) {
        return QStringLiteral("guest");
    }
    for (int i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (!(c.isLetterOrNumber() || c == QLatin1Char('-') || c == QLatin1Char('_'))) {
            text[i] = QLatin1Char('_');
        }
    }
    return text.left(40);
}

} // namespace

GuestRecorder::~GuestRecorder() {
    shutdown();
}

std::string GuestRecorder::recordingDirectory() {
    QString dir;
    config_t* config = obs_frontend_get_profile_config();
    if (config) {
        const char* mode = config_get_string(config, "Output", "Mode");
        const bool advanced = mode && QString::fromUtf8(mode).compare(
                                          QStringLiteral("Advanced"), Qt::CaseInsensitive) == 0;
        const char* path = advanced ? config_get_string(config, "AdvOut", "RecFilePath")
                                    : config_get_string(config, "SimpleOutput", "FilePath");
        if ((!path || !*path) && advanced) {
            path = config_get_string(config, "AdvOut", "FFFilePath");
        }
        if (path && *path) {
            dir = QString::fromUtf8(path);
        }
    }
    if (dir.isEmpty()) {
        dir = QDir::homePath() + QStringLiteral("/Videos");
    }
    QDir().mkpath(dir);
    return dir.toStdString();
}

bool GuestRecorder::audioInputCallback(void* param, uint64_t startTs, uint64_t /*endTs*/,
                                       uint64_t* outTs, uint32_t mixers,
                                       struct audio_output_data* mixes) {
    auto* rec = static_cast<Recording*>(param);
    if (!rec || rec->closing.load()) {
        *outTs = startTs;
        return true;
    }

    obs_source_t* source =
        rec->weakSource ? obs_weak_source_get_source(rec->weakSource) : nullptr;
    if (!source || obs_source_removed(source)) {
        if (source) {
            obs_source_release(source);
        }
        *outTs = startTs;
        return true;
    }

    if (obs_source_audio_pending(source)) {
        obs_source_release(source);
        return false;
    }

    const uint64_t sourceTs = obs_source_get_audio_timestamp(source);
    if (!sourceTs) {
        *outTs = startTs;
        obs_source_release(source);
        return true;
    }

    struct obs_source_audio_mix audio = {};
    obs_source_get_audio_mix(source, &audio);
    const size_t channels = audio_output_get_channels(rec->audio);
    for (size_t mix = 0; mix < MAX_AUDIO_MIXES; ++mix) {
        if ((mixers & (1u << mix)) == 0) {
            continue;
        }
        for (size_t ch = 0; ch < channels && ch < MAX_AUDIO_CHANNELS; ++ch) {
            float* out = mixes[mix].data[ch];
            const float* in = audio.output[0].data[ch];
            if (!out || !in) {
                continue;
            }
            for (size_t i = 0; i < AUDIO_OUTPUT_FRAMES; ++i) {
                float value = in[i];
                value = value > 1.0f ? 1.0f : (value < -1.0f ? -1.0f : value);
                out[i] = value;
            }
        }
    }
    *outTs = sourceTs;
    obs_source_release(source);
    return true;
}

void GuestRecorder::logStopped(const Recording* rec) {
    blog(LOG_INFO, "[GuestRecorder] ISO recording stopped guest=%s file=%s",
         rec->label.empty() ? rec->streamId.c_str() : rec->label.c_str(), rec->path.c_str());
}

void GuestRecorder::finalizeRecording(Recording* rec) {
    if (!rec) {
        return;
    }
    rec->closing.store(true);

    if (rec->output) {
        if (obs_output_active(rec->output)) {
            // The caller should wait for the output to stop first. Force it here
            // so the release below does not wait on a stuck output.
            obs_output_force_stop(rec->output);
        }
        obs_output_release(rec->output);
        rec->output = nullptr;
    }

    // The output pulls audio from this audio_t, so close it after the output.
    if (rec->audio) {
        audio_output_close(rec->audio);
        rec->audio = nullptr;
    }

    if (rec->showingInc && rec->weakSource) {
        obs_source_t* source = obs_weak_source_get_source(rec->weakSource);
        if (source) {
            obs_source_dec_showing(source);
            obs_source_release(source);
        }
    }

    if (rec->view) {
        obs_view_set_source(rec->view, 1, nullptr);
        obs_view_remove(rec->view);
        obs_view_destroy(rec->view);
        rec->view = nullptr;
        rec->video = nullptr;
    }

    if (rec->weakSource) {
        obs_weak_source_release(rec->weakSource);
        rec->weakSource = nullptr;
    }
    delete rec;
}

bool GuestRecorder::start(const std::string& streamId, const std::string& label,
                          obs_source_t* source, std::string& outPath, std::string& error) {
    outPath.clear();
    error.clear();
    if (streamId.empty() || !source) {
        error = "No OBS guest source for this guest";
        return false;
    }
    if (isRecording(streamId)) {
        error = "This guest is already recording";
        return false;
    }

    video_t* mainVideo = obs_get_video();
    audio_t* mainAudio = obs_get_audio();
    if (!mainVideo || !mainAudio) {
        error = "OBS video or audio is not ready";
        return false;
    }
    struct obs_video_info ovi = {};
    if (!obs_get_video_info(&ovi)) {
        error = "OBS video settings are not available";
        return false;
    }

    uint32_t width = obs_source_get_width(source);
    uint32_t height = obs_source_get_height(source);
    if (width == 0 || height == 0) {
        width = ovi.output_width;
        height = ovi.output_height;
    }
    if (width < 2 || height < 2) {
        error = "The guest source has no video size yet";
        return false;
    }
    width = std::min(width & ~1u, kMaxIsoWidth);
    height = std::min(height & ~1u, kMaxIsoHeight);

    const std::string directory = recordingDirectory();
    if (directory.empty()) {
        error = "No recording folder is set in OBS";
        return false;
    }
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    const QString baseName = QStringLiteral("iso_%1_%2")
                                 .arg(safeFileName(label.empty() ? streamId : label), stamp);
    QString path = QDir(QString::fromStdString(directory)).filePath(baseName + QStringLiteral(".mkv"));
    int suffix = 2;
    while (QFile::exists(path)) {
        path = QDir(QString::fromStdString(directory))
                   .filePath(baseName + QStringLiteral("_%1.mkv").arg(suffix++));
    }

    auto* rec = new Recording();
    rec->streamId = streamId;
    rec->label = label;
    rec->path = path.toStdString();
    rec->weakSource = obs_source_get_weak_source(source);
    rec->view = obs_view_create();
    if (!rec->weakSource || !rec->view) {
        error = "Could not create the recording view";
        finalizeRecording(rec);
        return false;
    }

    ovi.base_width = width;
    ovi.base_height = height;
    ovi.output_width = width;
    ovi.output_height = height;
    rec->video = obs_view_add2(rec->view, &ovi);
    if (!rec->video) {
        error = "Could not add the recording video view";
        finalizeRecording(rec);
        return false;
    }
    // Channel 1 is the guest; the view holds a reference and activates it.
    obs_view_set_source(rec->view, 1, source);

    struct audio_output_info audioInfo = {};
    audioInfo.name = "vdoninja_guest_iso";
    audioInfo.speakers = SPEAKERS_STEREO;
    audioInfo.samples_per_sec = audio_output_get_sample_rate(mainAudio);
    if (!audioInfo.samples_per_sec) {
        audioInfo.samples_per_sec = 48000;
    }
    audioInfo.format = AUDIO_FORMAT_FLOAT_PLANAR;
    audioInfo.input_param = rec;
    audioInfo.input_callback = &GuestRecorder::audioInputCallback;
    if (audio_output_open(&rec->audio, &audioInfo) != AUDIO_OUTPUT_SUCCESS || !rec->audio) {
        error = "Could not open the recording audio stream";
        finalizeRecording(rec);
        return false;
    }

    obs_data_t* settings = obs_data_create();
    obs_data_set_string(settings, "url", rec->path.c_str());
    obs_data_set_string(settings, "format_name", "matroska");
    obs_data_set_string(settings, "video_encoder", "libx264");
    obs_data_set_string(settings, "video_settings", "preset=veryfast");
    obs_data_set_int(settings, "video_bitrate", 4000);
    obs_data_set_int(settings, "gop_size", 120);
    obs_data_set_string(settings, "audio_encoder", "aac");
    obs_data_set_int(settings, "audio_bitrate", 160);
    const std::string outputName =
        "vdoninja_iso_" + streamId + "_" + stamp.toStdString() + "_" +
        std::to_string(g_outputCounter.fetch_add(1));
    rec->output = obs_output_create("ffmpeg_output", outputName.c_str(), settings, nullptr);
    obs_data_release(settings);
    if (!rec->output) {
        error = "The OBS ffmpeg_output type is not available (obs-ffmpeg)";
        finalizeRecording(rec);
        return false;
    }
    obs_output_set_media(rec->output, rec->video, rec->audio);
    obs_output_set_mixers(rec->output, 1);

    if (!obs_output_start(rec->output)) {
        const char* lastError = obs_output_get_last_error(rec->output);
        error = (lastError && *lastError) ? lastError
                                          : "OBS could not start the recording output";
        finalizeRecording(rec);
        std::remove(path.toStdString().c_str());
        return false;
    }

    rec->showingInc = true;
    obs_source_inc_showing(source);

    {
        std::lock_guard<std::mutex> guard(lock_);
        recordings_.push_back(rec);
    }
    outPath = rec->path;
    blog(LOG_INFO, "[GuestRecorder] ISO recording started guest=%s file=%s (%ux%u)",
         label.empty() ? streamId.c_str() : label.c_str(), rec->path.c_str(),
         static_cast<unsigned>(width), static_cast<unsigned>(height));
    return true;
}

bool GuestRecorder::stop(const std::string& streamId) {
    Recording* rec = nullptr;
    {
        std::lock_guard<std::mutex> guard(lock_);
        for (Recording* candidate : recordings_) {
            if (candidate->streamId == streamId && !candidate->stopRequested) {
                candidate->stopRequested = true;
                candidate->stopRequestedNs = os_gettime_ns();
                candidate->closing.store(true);
                rec = candidate;
                break;
            }
        }
    }
    if (!rec) {
        return false;
    }
    // obs_output_stop only asks OBS to stop. poll() releases the output and
    // closes the file after OBS reports that the output is no longer active.
    if (rec->output && obs_output_active(rec->output)) {
        obs_output_stop(rec->output);
    }
    return true;
}

void GuestRecorder::stopAll() {
    const uint64_t now = os_gettime_ns();
    std::vector<Recording*> toStop;
    {
        std::lock_guard<std::mutex> guard(lock_);
        for (Recording* rec : recordings_) {
            if (rec->stopRequested) {
                continue;
            }
            rec->stopRequested = true;
            rec->stopRequestedNs = now;
            rec->closing.store(true);
            toStop.push_back(rec);
        }
    }
    for (Recording* rec : toStop) {
        if (rec->output && obs_output_active(rec->output)) {
            obs_output_stop(rec->output);
        }
    }
}

void GuestRecorder::poll() {
    const uint64_t now = os_gettime_ns();
    std::vector<Recording*> finished;
    std::vector<Recording*> toForce;
    std::vector<Recording*> slow;
    {
        std::lock_guard<std::mutex> guard(lock_);
        for (auto it = recordings_.begin(); it != recordings_.end();) {
            Recording* rec = *it;
            if (!rec->stopRequested) {
                ++it;
                continue;
            }
            if (!rec->output || !obs_output_active(rec->output)) {
                finished.push_back(rec);
                it = recordings_.erase(it);
                continue;
            }
            if (!rec->forceStopSent && now - rec->stopRequestedNs >= kForceStopAfterNs) {
                rec->forceStopSent = true;
                rec->forceStopSentNs = now;
                toForce.push_back(rec);
            } else if (rec->forceStopSent && !rec->slowLogged &&
                       now - rec->forceStopSentNs >= kSlowStopWarnAfterNs) {
                rec->slowLogged = true;
                slow.push_back(rec);
            }
            ++it;
        }
    }
    for (Recording* rec : toForce) {
        if (rec->output && obs_output_active(rec->output)) {
            obs_output_force_stop(rec->output);
        }
    }
    for (Recording* rec : slow) {
        blog(LOG_WARNING, "[GuestRecorder] ISO recording stop is slow guest=%s file=%s",
             rec->label.empty() ? rec->streamId.c_str() : rec->label.c_str(),
             rec->path.c_str());
    }
    for (Recording* rec : finished) {
        logStopped(rec);
        finalizeRecording(rec);
    }
}

void GuestRecorder::shutdown() {
    stopAll();
    const uint64_t deadline = os_gettime_ns() + 3000000000ULL;
    for (;;) {
        poll();
        {
            std::lock_guard<std::mutex> guard(lock_);
            if (recordings_.empty()) {
                return;
            }
        }
        if (os_gettime_ns() >= deadline) {
            break;
        }
        os_sleep_ms(10);
    }
    // Last resort on unload: release what is left and accept a short wait.
    std::vector<Recording*> left;
    {
        std::lock_guard<std::mutex> guard(lock_);
        left.swap(recordings_);
    }
    for (Recording* rec : left) {
        logStopped(rec);
        finalizeRecording(rec);
    }
}

bool GuestRecorder::isRecording(const std::string& streamId) const {
    std::lock_guard<std::mutex> guard(lock_);
    for (const Recording* rec : recordings_) {
        if (rec->streamId == streamId && !rec->stopRequested) {
            return true;
        }
    }
    return false;
}

int GuestRecorder::activeCount() const {
    std::lock_guard<std::mutex> guard(lock_);
    int count = 0;
    for (const Recording* rec : recordings_) {
        if (!rec->stopRequested) {
            ++count;
        }
    }
    return count;
}
