// Headless tests for the plugin-side perf registry (IVP_OP_QUERY_PERF).
//
// No GL, no context, no sandbox: aggregation, the sample ring and the
// serializer are the parts that can silently go wrong, so they are tested
// directly. The blob is parsed with the same rules the client applies.

#include "perf_registry.h"

#include "imageplugin/perf.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
    int Fail(const char* message)
    {
        std::fprintf(stderr, "perf registry test: %s\n", message);
        return 1;
    }

    struct Parsed
    {
        IvpPerfHeader header{};
        std::vector<IvpPerfRecord> records;
        std::vector<IvpPerfSample> samples;
    };

    // Mirrors the client parser: header, then strided records, then strided
    // samples, all bounds checked.
    bool Parse(const std::vector<unsigned char>& blob, Parsed& out)
    {
        if (blob.size() < sizeof(IvpPerfHeader))
            return false;
        std::memcpy(&out.header, blob.data(), sizeof(IvpPerfHeader));
        if (out.header.magic != IVP_PERF_MAGIC ||
            out.header.version != IVP_PERF_VERSION ||
            out.header.record_size < sizeof(IvpPerfRecord) ||
            out.header.sample_size < sizeof(IvpPerfSample))
            return false;
        const uint64_t needed = sizeof(IvpPerfHeader) +
            static_cast<uint64_t>(out.header.record_count) *
                out.header.record_size +
            static_cast<uint64_t>(out.header.sample_count) *
                out.header.sample_size;
        if (needed > blob.size())
            return false;

        const unsigned char* cursor = blob.data() + sizeof(IvpPerfHeader);
        for (uint32_t i = 0; i < out.header.record_count; ++i)
        {
            IvpPerfRecord record{};
            std::memcpy(&record, cursor, sizeof(record));
            out.records.push_back(record);
            cursor += out.header.record_size;
        }
        for (uint32_t i = 0; i < out.header.sample_count; ++i)
        {
            IvpPerfSample sample{};
            std::memcpy(&sample, cursor, sizeof(sample));
            out.samples.push_back(sample);
            cursor += out.header.sample_size;
        }
        return true;
    }

    const IvpPerfRecord* Find(const Parsed& parsed, uint32_t opcode)
    {
        for (const IvpPerfRecord& record : parsed.records)
        {
            if (record.opcode == opcode)
                return &record;
        }
        return nullptr;
    }
}

int main()
{
    // ---- Aggregation: counts, min/max/last/total, failures ----------------
    {
        ImageGL::PerfRegistry registry;
        registry.Record(IVP_OP_SCALE, 1000, 5000, 0, true);
        registry.Record(IVP_OP_SCALE, 7000, 3000, 0, true);
        registry.Record(IVP_OP_SCALE, 11000, 9000, 0, false);
        registry.Record(IVP_OP_SDR2HDR, 21000, 120, 0, true);

        const IvpQueryPerfConfig config = {
            sizeof(IvpQueryPerfConfig),
            IVP_PERF_QUERY_INCLUDE_SAMPLES, 0, 16
        };
        std::vector<unsigned char> blob(IVP_PERF_SNAPSHOT_BYTES, 0);
        const size_t written = registry.Serialize(blob.data(), blob.size(),
            config);
        if (written == 0)
            return Fail("serialize wrote nothing");
        blob.resize(written);

        Parsed parsed;
        if (!Parse(blob, parsed))
            return Fail("blob did not parse");
        if (parsed.header.total_calls != 4)
            return Fail("total_calls was not counted");
        if (parsed.records.size() != 2)
            return Fail("expected one record per opcode");

        const IvpPerfRecord* scale = Find(parsed, IVP_OP_SCALE);
        if (scale == nullptr)
            return Fail("scale aggregate is missing");
        if (scale->count != 3 || scale->failures != 1)
            return Fail("scale count/failures were not tracked");
        if (scale->last_us != 9000.0 || scale->min_us != 3000.0 ||
            scale->max_us != 9000.0 || scale->total_us != 17000.0)
            return Fail("scale timings were not aggregated");
        if (std::strcmp(scale->name, "scale") != 0)
            return Fail("scale name was not filled");

        const IvpPerfRecord* hdr = Find(parsed, IVP_OP_SDR2HDR);
        if (hdr == nullptr || hdr->count != 1 || hdr->failures != 0)
            return Fail("sdr2hdr aggregate is wrong");

        if (parsed.samples.size() != 4)
            return Fail("samples were not all serialized");
        if (parsed.samples.back().opcode != IVP_OP_SDR2HDR ||
            parsed.samples.back().seq != 4 ||
            parsed.samples.back().duration_us != 120)
            return Fail("samples are not in call order");
        if (parsed.header.flags & IVP_PERF_FLAG_GPU_TIMING)
            return Fail("GPU timing flag was set without GPU numbers");
    }

    // ---- Sample budget, opcode filter, ring overflow ----------------------
    {
        ImageGL::PerfRegistry registry;
        for (int i = 0; i < static_cast<int>(ImageGL::PerfRegistry::kMaxSamples)
                + 5; ++i)
            registry.Record(IVP_OP_SCALE, static_cast<uint64_t>(i) * 10,
                static_cast<uint64_t>(i + 1), 0, true);
        registry.Record(IVP_OP_DENOISE, 1, 42, 0, true);

        IvpQueryPerfConfig config = {
            sizeof(IvpQueryPerfConfig), IVP_PERF_QUERY_INCLUDE_SAMPLES, 0, 3
        };
        std::vector<unsigned char> blob(IVP_PERF_SNAPSHOT_BYTES, 0);
        size_t written = registry.Serialize(blob.data(), blob.size(), config);
        if (written == 0)
            return Fail("serialize wrote nothing (budget case)");
        blob.resize(written);

        Parsed parsed;
        if (!Parse(blob, parsed))
            return Fail("blob did not parse (budget case)");
        if (parsed.samples.size() != 3)
            return Fail("sample budget was ignored");
        if (parsed.samples.back().opcode != IVP_OP_DENOISE)
            return Fail("budget did not keep the newest samples");
        if (parsed.header.dropped_samples != 6)
            return Fail("ring overflow was not reported");

        // Filter: only denoise aggregates and samples.
        config.opcode_filter = IVP_OP_DENOISE;
        config.max_samples = 0;
        written = registry.Serialize(blob.data(), blob.size(), config);
        blob.resize(written);
        Parsed filtered;
        if (!Parse(blob, filtered))
            return Fail("blob did not parse (filter case)");
        if (filtered.records.size() != 1 ||
            filtered.records[0].opcode != IVP_OP_DENOISE)
            return Fail("opcode filter did not drop other aggregates");
        if (filtered.samples.size() != 1 ||
            filtered.samples[0].opcode != IVP_OP_DENOISE)
            return Fail("opcode filter did not drop other samples");
    }

    // ---- Capacity clamp, reset semantics ---------------------------------
    {
        ImageGL::PerfRegistry registry;
        for (int i = 0; i < 10; ++i)
            registry.Record(IVP_OP_SCALE, static_cast<uint64_t>(i),
                static_cast<uint64_t>(i + 1), 0, true);

        const IvpQueryPerfConfig config = {
            sizeof(IvpQueryPerfConfig), IVP_PERF_QUERY_INCLUDE_SAMPLES, 0, 0
        };
        const size_t capacity = sizeof(IvpPerfHeader) +
            sizeof(IvpPerfRecord) + 3 * sizeof(IvpPerfSample);
        std::vector<unsigned char> blob(capacity, 0);
        const size_t written = registry.Serialize(blob.data(), blob.size(),
            config);
        if (written != capacity)
            return Fail("capacity clamp did not fill the buffer exactly");
        Parsed parsed;
        if (!Parse(blob, parsed))
            return Fail("clamped blob did not parse");
        if (!(parsed.header.flags & IVP_PERF_FLAG_TRUNCATED))
            return Fail("truncation flag was not set");
        if (parsed.samples.size() != 3)
            return Fail("wrong number of samples survived the clamp");
        if (parsed.samples.back().seq != 10)
            return Fail("clamp did not keep the newest samples");

        // Too small for even the header: nothing is written.
        if (registry.Serialize(blob.data(), sizeof(IvpPerfHeader) - 1, config)
                != 0)
            return Fail("undersized buffer was accepted");

        // Reset clears counters but keeps seq monotonic.
        IvpQueryPerfConfig resetting = config;
        resetting.flags = static_cast<uint32_t>(IVP_PERF_QUERY_RESET);
        const size_t afterReset = registry.Serialize(blob.data(), blob.size(),
            resetting);
        if (afterReset == 0)
            return Fail("reset serialize wrote nothing");
        registry.Record(IVP_OP_SCALE, 100, 7, 0, true);
        std::vector<unsigned char> fresh(IVP_PERF_SNAPSHOT_BYTES, 0);
        const size_t freshBytes = registry.Serialize(fresh.data(), fresh.size(),
            config);
        fresh.resize(freshBytes);
        Parsed parsedFresh;
        if (!Parse(fresh, parsedFresh))
            return Fail("post-reset blob did not parse");
        if (parsedFresh.header.total_calls != 1)
            return Fail("reset did not clear total_calls");
        const IvpPerfRecord* scale = Find(parsedFresh, IVP_OP_SCALE);
        if (scale == nullptr || scale->count != 1)
            return Fail("reset did not clear the aggregates");
        if (parsedFresh.samples.size() != 1)
            return Fail("reset did not clear the sample ring");
        if (parsedFresh.samples[0].seq <= 10)
            return Fail("seq went backwards across a reset");
    }

    std::printf("perf registry test: ok\n");
    return 0;
}
