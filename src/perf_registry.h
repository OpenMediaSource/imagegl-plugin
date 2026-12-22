#ifndef IMAGEGL_PERF_REGISTRY_H
#define IMAGEGL_PERF_REGISTRY_H

// Plugin-side performance counters for IVP_OP_QUERY_PERF.
//
// The host cannot measure what happens inside the plugin: a ScopedTimer around
// the round trip only sees queueing + pipe + return. So the plugin times every
// invoke() itself, keeps a per-op aggregate plus a ring of recent samples, and
// hands the whole thing over when the host asks.
//
// Deliberately independent of GL: the aggregation, the ring and the serializer
// are plain C++ so they can be unit tested without a context.

#include "imageplugin/configs.h"
#include "imageplugin/perf.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>

namespace ImageGL
{
    class PerfRegistry
    {
    public:
        PerfRegistry();

        // One completed call. `startUs` is microseconds since create() (the
        // plugin's own monotonic base), `gpuUs` is 0 when unavailable. Failures
        // are counted too: they are the first thing to look at when a pipeline
        // starts returning errors.
        void Record(uint32_t opcode, uint64_t startUs, uint64_t durationUs,
            uint64_t gpuUs, bool ok);

        // Serializes header + aggregates + samples into `dst`. Returns the
        // bytes written (0 when the buffer cannot even hold a header). Output
        // is clamped on record boundaries and flagged TRUNCATED when the sample
        // ring did not fit.
        size_t Serialize(void* dst, size_t capacity,
            const IvpQueryPerfConfig& config);

        // Microseconds since this registry was created; also the base for
        // sample timestamps.
        uint64_t NowUs() const;

        // Drops counters and samples but keeps the sequence number rising, so a
        // monitor that dedupes on seq never sees it go backwards.
        void Reset();

        static const char* OpcodeName(uint32_t opcode);

        static const size_t kMaxSamples = IVP_PERF_REFERENCE_SAMPLES;

    private:
        struct OpStat
        {
            uint64_t count = 0;
            uint64_t failures = 0;
            double lastUs = 0.0;
            double minUs = 0.0;
            double maxUs = 0.0;
            double totalUs = 0.0;
            double gpuLastUs = 0.0;
            double gpuTotalUs = 0.0;
        };

        // Caller must hold mutex_. 0 in statOpcodes_ marks a free slot;
        // IVP_OP_VENDOR_BASE and above are never recorded, so 0 stays free.
        OpStat& StatFor(uint32_t opcode);

        mutable std::mutex mutex_;
        std::array<OpStat, IVP_MAX_PERF_RECORDS> stats_{};
        std::array<uint32_t, IVP_MAX_PERF_RECORDS> statOpcodes_{};
        std::deque<IvpPerfSample> samples_;
        uint64_t seq_ = 0;
        uint64_t dropped_ = 0;
        uint64_t totalCalls_ = 0;
        std::chrono::steady_clock::time_point epoch_;
    };
} // namespace ImageGL

#endif // IMAGEGL_PERF_REGISTRY_H
