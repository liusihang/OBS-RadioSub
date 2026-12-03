// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <array>
#include <atomic>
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
    static constexpr size_t maxBlocks = 64;
    std::array<AudioBlock,maxBlocks> blocks_;
    std::atomic<uint64_t> head_{0},tail_{0},generation_{1};
public:
    bool push(const float *const *planes, uint32_t frames, uint32_t rate, uint32_t channels,
              int speakers, int64_t timestampNs, int64_t receivedNs, int64_t syncNs, bool muted)
    {
        // One selected source serializes its callbacks; the process thread is
        // the only consumer. A busy consumer never turns into a lost PCM block.
        if (!frames || frames > 16384 || !rate || channels == 0 || channels > 8) return false;
        const auto head=head_.load(std::memory_order_relaxed);
        if (head-tail_.load(std::memory_order_acquire)>=maxBlocks) return false;
        AudioBlock block;
        block.frames=frames; block.rate=rate; block.channels=channels; block.speakers=speakers;
        block.timestampNs=timestampNs; block.receivedNs=receivedNs; block.syncNs=syncNs;
        block.generation=generation_.load(std::memory_order_acquire); block.muted=muted;
        block.samples.resize(size_t(frames)*channels);
        for (uint32_t channel=0; channel<channels; ++channel) {
            if (planes[channel]) std::copy_n(planes[channel], frames, block.samples.data()+size_t(channel)*frames);
            else std::fill_n(block.samples.data()+size_t(channel)*frames, frames, 0.f);
        }
        blocks_[head%maxBlocks]=std::move(block);
        head_.store(head+1,std::memory_order_release);
        return true;
    }
    bool pop(AudioBlock &block)
    {
        auto tail=tail_.load(std::memory_order_relaxed);
        while (tail!=head_.load(std::memory_order_acquire)) {
            block=std::move(blocks_[tail%maxBlocks]);
            tail_.store(++tail,std::memory_order_release);
            if (block.generation==generation_.load(std::memory_order_acquire)) return true;
        }
        return false;
    }
    // A media/control thread can invalidate queued audio without touching
    // either producer or consumer indices. The consumer discards old epochs.
    void reset() { generation_.fetch_add(1,std::memory_order_acq_rel); }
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
