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

#include <mutex>
#include <string>
#include <vector>

/// @brief Local ISO recorder for one OBS guest source per recording.
///
/// OBS has no public "record one source" output. This manager builds the same
/// pipeline that the Source Record plugin uses for its Custom ffmpeg output:
///
///   - a private obs_view_t with its own video_t (obs_view_add2). The OBS video
///     thread renders the guest source into that view every frame.
///   - a private audio_t (audio_output_open) whose callback copies the audio of
///     the guest source (obs_source_get_audio_mix).
///   - an "ffmpeg_output" output that encodes and muxes video and audio to a
///     local .mkv file (libx264 + aac). No OBS encoders or main mix are used.
///
/// Each guest gets its own file: <OBS recording folder>/iso_<name>_<time>.mkv.
/// Stop calls do not wait: they ask OBS to stop and return at once. A UI timer
/// calls poll() to finalize each stopped file when OBS has released the output.
/// All methods except the audio callback run on the OBS UI thread.
class GuestRecorder {
public:
    GuestRecorder() = default;
    ~GuestRecorder();

    GuestRecorder(const GuestRecorder&) = delete;
    GuestRecorder& operator=(const GuestRecorder&) = delete;

    /// @brief Start recording one guest source.
    /// @param streamId Guest stream ID (key)
    /// @param label Guest label (used in the file name and log)
    /// @param source OBS guest source (the "Guest Video Feed" source)
    /// @param outPath Receives the full output path on success
    /// @param error Receives a reason on failure
    /// @return true when the output started
    bool start(const std::string& streamId, const std::string& label, obs_source_t* source,
               std::string& outPath, std::string& error);

    /// @brief Ask OBS to stop one guest's recording. Returns at once.
    /// poll() finalizes the file after the output has stopped.
    bool stop(const std::string& streamId);

    /// @brief Ask OBS to stop every recording. Returns at once.
    void stopAll();

    /// @brief Finalize recordings that OBS has stopped. Call from a UI timer.
    void poll();

    /// @brief Stop everything and wait for the files to close. Use on unload.
    /// Bounded to a few seconds in total; poll() does not need it.
    void shutdown();

    /// @brief True while the guest has an active ISO recording.
    bool isRecording(const std::string& streamId) const;

    /// @brief Number of active recordings.
    int activeCount() const;

    /// @brief OBS recording folder (profile setting), created if needed.
    static std::string recordingDirectory();

private:
    struct Recording;

    static bool audioInputCallback(void* param, uint64_t startTs, uint64_t endTs,
                                   uint64_t* outTs, uint32_t mixers,
                                   struct audio_output_data* mixes);
    void finalizeRecording(Recording* rec);
    void logStopped(const Recording* rec);

    std::vector<Recording*> recordings_;
    mutable std::mutex lock_;
};
