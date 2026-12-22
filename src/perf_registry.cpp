#include "perf_registry.h"

#include <cstring>
#include <vector>

namespace ImageGL
{
    namespace
    {
        struct OpcodeNameEntry
        {
            uint32_t opcode;
            const char* name;
        };

        const OpcodeNameEntry kOpcodeNames[] = {
            { IVP_OP_FORMAT_CONVERT, "format_convert" },
            { IVP_OP_SCALE, "scale" },
            { IVP_OP_DENOISE, "denoise" },
            { IVP_OP_RESTORE, "restore" },
            { IVP_OP_DEBLUR, "deblur" },
            { IVP_OP_POSTPROCESS, "postprocess" },
            { IVP_OP_WATERMARK, "watermark" },
            { IVP_OP_SDR2HDR, "sdr2hdr" },
            { IVP_OP_HDR2SDR, "hdr2sdr" },
            { IVP_OP_QUERY_PERF, "query_perf" },
        };

        void CopyName(char (&dst)[IVP_PERF_NAME_MAX], const char* src)
        {
            std::memset(dst, 0, sizeof(dst));
            if (src == nullptr)
                return;
            std::strncpy(dst, src, sizeof(dst) - 1);
        }
    }

    PerfRegistry::PerfRegistry()
        : epoch_(std::chrono::steady_clock::now())
    {
    }

    uint64_t PerfRegistry::NowUs() const
    {
        const auto now = std::chrono::steady_clock::now();
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                now - epoch_).count());
    }

    const char* PerfRegistry::OpcodeName(uint32_t opcode)
    {
        for (const OpcodeNameEntry& entry : kOpcodeNames)
        {
            if (entry.opcode == opcode)
                return entry.name;
        }
        return "";
    }

    PerfRegistry::OpStat& PerfRegistry::StatFor(uint32_t opcode)
    {
        for (uint32_t i = 0; i < IVP_MAX_PERF_RECORDS; ++i)
        {
            if (statOpcodes_[i] == opcode)
                return stats_[i];
        }
        // 0 is the free-slot marker; opcode 0 is not a valid operation and the
        // caller never records the query itself.
        for (uint32_t i = 0; i < IVP_MAX_PERF_RECORDS; ++i)
        {
            if (statOpcodes_[i] == 0)
            {
                statOpcodes_[i] = opcode;
                stats_[i] = OpStat();
                return stats_[i];
            }
        }
        // Table exhausted (a vendor plugin with more than IVP_MAX_PERF_RECORDS
        // distinct opcodes): fold everything into the last slot rather than
        // dropping the measurement.
        return stats_[IVP_MAX_PERF_RECORDS - 1];
    }

    void PerfRegistry::Record(uint32_t opcode, uint64_t startUs,
        uint64_t durationUs, uint64_t gpuUs, bool ok)
    {
        std::lock_guard<std::mutex> lock(mutex_);
        OpStat& stat = StatFor(opcode);
        if (stat.count == 0)
        {
            stat.minUs = static_cast<double>(durationUs);
            stat.maxUs = static_cast<double>(durationUs);
        }
        stat.count += 1;
        if (!ok)
            stat.failures += 1;
        stat.lastUs = static_cast<double>(durationUs);
        stat.totalUs += static_cast<double>(durationUs);
        if (static_cast<double>(durationUs) < stat.minUs)
            stat.minUs = static_cast<double>(durationUs);
        if (static_cast<double>(durationUs) > stat.maxUs)
            stat.maxUs = static_cast<double>(durationUs);
        stat.gpuLastUs = static_cast<double>(gpuUs);
        stat.gpuTotalUs += static_cast<double>(gpuUs);
        totalCalls_ += 1;

        IvpPerfSample sample{};
        sample.struct_size = sizeof(IvpPerfSample);
        sample.opcode = opcode;
        sample.seq = ++seq_;
        sample.start_us = startUs;
        sample.duration_us = durationUs;
        sample.gpu_us = gpuUs;
        if (samples_.size() >= kMaxSamples)
        {
            samples_.pop_front();
            dropped_ += 1;
        }
        samples_.push_back(sample);
    }

    void PerfRegistry::Reset()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stats_ = {};
        statOpcodes_ = {};
        samples_.clear();
        dropped_ = 0;
        totalCalls_ = 0;
        // seq_ keeps rising on purpose: a host dedupes samples on it.
    }

    size_t PerfRegistry::Serialize(void* dst, size_t capacity,
        const IvpQueryPerfConfig& config)
    {
        if (dst == nullptr || capacity < sizeof(IvpPerfHeader))
            return 0;

        std::lock_guard<std::mutex> lock(mutex_);

        const uint32_t filter = config.opcode_filter;
        const bool wantSamples =
            (config.flags & IVP_PERF_QUERY_INCLUDE_SAMPLES) != 0;
        const bool resetAfter =
            (config.flags & IVP_PERF_QUERY_RESET) != 0;

        uint32_t recordCount = 0;
        for (uint32_t i = 0; i < IVP_MAX_PERF_RECORDS; ++i)
        {
            const uint32_t opcode = statOpcodes_[i];
            if (opcode != 0 && (filter == 0 || opcode == filter))
                ++recordCount;
        }

        const size_t headerBytes = sizeof(IvpPerfHeader);
        const size_t recordsBytes =
            static_cast<size_t>(recordCount) * sizeof(IvpPerfRecord);
        if (headerBytes + recordsBytes > capacity)
            return 0;

        // Select the newest matching samples, oldest first, within the caller's
        // budget and whatever still fits after the aggregates.
        std::vector<const IvpPerfSample*> selected;
        if (wantSamples)
        {
            const size_t budget = config.max_samples != 0
                ? config.max_samples : samples_.size();
            for (const IvpPerfSample& sample : samples_)
            {
                if (filter != 0 && sample.opcode != filter)
                    continue;
                selected.push_back(&sample);
            }
            const size_t skip = selected.size() > budget
                ? selected.size() - budget : 0;
            selected.erase(selected.begin(), selected.begin() + skip);
        }

        size_t room = capacity - headerBytes - recordsBytes;
        size_t sampleCount = selected.size();
        bool truncated = false;
        if (sampleCount * sizeof(IvpPerfSample) > room)
        {
            sampleCount = room / sizeof(IvpPerfSample);
            // Keep the newest ones: they describe the state the host just saw.
            selected.erase(selected.begin(),
                selected.end() - static_cast<std::ptrdiff_t>(sampleCount));
            truncated = true;
        }

        unsigned char* out = static_cast<unsigned char*>(dst);
        IvpPerfHeader header{};
        header.magic = IVP_PERF_MAGIC;
        header.version = IVP_PERF_VERSION;
        header.struct_size = sizeof(IvpPerfHeader);
        header.record_size = sizeof(IvpPerfRecord);
        header.record_count = recordCount;
        header.sample_size = sizeof(IvpPerfSample);
        header.sample_count = static_cast<uint32_t>(sampleCount);
        header.flags = truncated
            ? static_cast<uint32_t>(IVP_PERF_FLAG_TRUNCATED) : 0u;
        // No GPU flag: this build reports wall-clock time only. The host hides
        // the GPU column instead of drawing zeros as if they were measurements.
        header.uptime_us = NowUs();
        header.total_calls = totalCalls_;
        header.dropped_samples = dropped_;
        header.capabilities = 0;
        header.reserved = 0;
        std::memcpy(out, &header, sizeof(header));

        unsigned char* cursor = out + headerBytes;
        for (uint32_t i = 0; i < IVP_MAX_PERF_RECORDS; ++i)
        {
            const uint32_t opcode = statOpcodes_[i];
            if (opcode == 0 || (filter != 0 && opcode != filter))
                continue;
            const OpStat& stat = stats_[i];
            IvpPerfRecord record{};
            record.struct_size = sizeof(IvpPerfRecord);
            record.opcode = opcode;
            record.count = stat.count;
            record.failures = stat.failures;
            record.last_us = stat.lastUs;
            record.min_us = stat.minUs;
            record.max_us = stat.maxUs;
            record.total_us = stat.totalUs;
            record.gpu_last_us = stat.gpuLastUs;
            record.gpu_total_us = stat.gpuTotalUs;
            CopyName(record.name, OpcodeName(opcode));
            std::memcpy(cursor, &record, sizeof(record));
            cursor += sizeof(record);
        }

        for (const IvpPerfSample* sample : selected)
        {
            std::memcpy(cursor, sample, sizeof(IvpPerfSample));
            cursor += sizeof(IvpPerfSample);
        }

        const size_t written = static_cast<size_t>(cursor - out);

        if (resetAfter)
        {
            stats_ = {};
            statOpcodes_ = {};
            samples_.clear();
            dropped_ = 0;
            totalCalls_ = 0;
        }

        return written;
    }
} // namespace ImageGL
