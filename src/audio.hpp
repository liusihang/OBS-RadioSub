// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <vector>

namespace radiosub {
struct AudioBlock {
    std::vector<float> samples; // source's planar float32, unmodified
    uint32_t frames = 0, rate = 0, channels = 0;
    int speakers = 0;
    int64_t timestampNs = 0, receivedNs = 0, syncNs = 0;
    uint64_t generation = 0;
    bool muted = false;
};

// Only copies PCM in the OBS callback. No pipe writes, resampling or matching.
class AudioQueue {
    std::mutex mutex_;
    std::deque<AudioBlock> blocks_;
    uint64_t generation_ = 1;
    static constexpr size_t maxBlocks = 64;
public:
    bool push(const float *const *planes, uint32_t frames, uint32_t rate, uint32_t channels,
              int speakers, int64_t timestampNs, int64_t receivedNs, int64_t syncNs, bool muted)
    {
        // Never wait for the process thread while holding an OBS audio callback.
        std::unique_lock lock(mutex_, std::try_to_lock);
        if (!lock.owns_lock()) return false;
        if (!frames || frames > 16384 || !rate || channels == 0 || channels > 8) return false;
        if (blocks_.size() >= maxBlocks) { blocks_.clear(); ++generation_; }
        AudioBlock block;
        block.frames=frames; block.rate=rate; block.channels=channels; block.speakers=speakers;
        block.timestampNs=timestampNs; block.receivedNs=receivedNs; block.syncNs=syncNs;
        block.generation=generation_; block.muted=muted;
        block.samples.resize(size_t(frames)*channels);
        for (uint32_t channel=0; channel<channels; ++channel) {
            if (planes[channel]) std::copy_n(planes[channel], frames, block.samples.data()+size_t(channel)*frames);
            else std::fill_n(block.samples.data()+size_t(channel)*frames, frames, 0.f);
        }
        blocks_.push_back(std::move(block));
        return true;
    }
    bool pop(AudioBlock &block)
    {
        std::lock_guard lock(mutex_);
        if (blocks_.empty()) return false;
        block=std::move(blocks_.front()); blocks_.pop_front(); return true;
    }
    void reset() { std::lock_guard lock(mutex_); blocks_.clear(); ++generation_; }
};

struct SourceClock {
    int64_t adjust = 0, expected = 0, lastSync = 0;
    bool initialized = false;
    // Match libobs' source timing convention. Source capture callbacks contain
    // original source PTS, before source timing_adjust and sync_offset.
    int64_t map(int64_t raw, int64_t received, int64_t sync, uint32_t frames, uint32_t rate, bool &discontinuity)
    {
        const auto closeToHost = std::llabs(raw-received) < 2'000'000'000LL;
        discontinuity = initialized && (std::llabs(raw-expected)>120'000'000LL || sync!=lastSync);
        if (!initialized || discontinuity) adjust=closeToHost ? 0 : received-raw;
        else if (closeToHost) adjust=0;
        // Like libobs, smooth small timestamp rounding differences.
        if (initialized && !discontinuity && std::llabs(raw-expected)<70'000'000LL) raw=expected;
        expected=raw+int64_t(frames)*1'000'000'000LL/rate;
        initialized=true; lastSync=sync;
        return raw+adjust+sync;
    }
};
} // namespace radiosub
