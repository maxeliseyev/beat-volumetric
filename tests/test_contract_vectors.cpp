// Reference vectors of the onset contract with beat-equalizer
// (docs/decisions/0002-rust-core.md, "Контракт с beat-equalizer";
// contract/onset-vectors/README.md). The synthetic signals are described in
// scenarios.csv and rebuilt here; the detector must give the events in
// events.csv and the per-frame flux in flux.csv. Every implementation runs
// these: C++ and Rust here, the Rust core again in cargo test.
//
// BEAT_LEVELER_WRITE_VECTORS=1 rewrites events.csv and flux.csv from the C++
// detector instead of checking them; review the diff before committing it.

#include "Implementations.h"

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace
{

using namespace beat::leveler;

const std::string directory = BEAT_LEVELER_CONTRACT_DIR;

struct VectorHit
{
    double seconds = 0.0;
    double level = 0.0;
    bool noise = false;
    double toneHz = 0.0;
    double decaySeconds = 0.0;
    double click = 0.0;
};

struct Scenario
{
    std::string name;
    double rate = 48000.0;
    double seconds = 0.0;
    std::uint32_t seed = 1;
    std::vector<VectorHit> hits;
};

std::vector<std::vector<std::string>> readCsv(const std::string& path)
{
    std::ifstream file(path);
    REQUIRE(file.good());
    std::vector<std::vector<std::string>> rows;
    std::string line;
    std::getline(file, line); // header
    while (std::getline(file, line))
    {
        if (line.empty())
            continue;
        std::vector<std::string> fields;
        std::stringstream stream(line);
        std::string field;
        while (std::getline(stream, field, ','))
            fields.push_back(field);
        rows.push_back(fields);
    }
    return rows;
}

std::vector<Scenario> scenarios()
{
    std::vector<Scenario> result;
    for (const auto& row : readCsv(directory + "/scenarios.csv"))
    {
        REQUIRE(row.size() == 10);
        if (result.empty() || result.back().name != row[0])
            result.push_back({ row[0], std::stod(row[1]), std::stod(row[2]),
                               static_cast<std::uint32_t>(std::stoul(row[3])), {} });
        result.back().hits.push_back({ std::stod(row[4]), std::stod(row[5]), row[6] == "noise", std::stod(row[7]),
                                       std::stod(row[8]), std::stod(row[9]) });
    }
    return result;
}

// The generator of contract/onset-vectors/README.md, step by step.
std::vector<float> render(const Scenario& scenario)
{
    constexpr double pi = 3.141592653589793;
    const auto length = static_cast<std::size_t>(std::llround(scenario.seconds * scenario.rate));
    std::vector<float> signal(length, 0.0f);
    std::uint32_t state = scenario.seed;
    auto noise = [&state] {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return static_cast<float>(state >> 8) * (1.0f / 8388608.0f) - 1.0f;
    };
    for (const auto& hit : scenario.hits)
    {
        const auto start = static_cast<std::size_t>(std::llround(hit.seconds * scenario.rate));
        const auto end = std::min(length, start + static_cast<std::size_t>(std::llround(1.5 * scenario.rate)));
        for (auto index = start; index < end; ++index)
        {
            const auto time = static_cast<double>(index - start) / scenario.rate;
            const auto random = static_cast<double>(noise());
            const auto value = hit.noise ? (0.7 * random + 0.3 * std::sin(2.0 * pi * 200.0 * time))
                                               * std::exp(-time / hit.decaySeconds)
                                         : std::sin(2.0 * pi * hit.toneHz * time) * std::exp(-time / hit.decaySeconds)
                                               + hit.click * random * std::exp(-time / 0.003);
            signal[index] += static_cast<float>(hit.level * value);
        }
    }
    return signal;
}

struct Observed
{
    std::vector<OnsetEvent> events;
    std::vector<std::pair<std::int64_t, float>> flux;
};

// The first window as one block, then one hop at a time: each later block
// ends exactly one frame, whose flux lastFlux() then reports.
template <typename Detector>
Observed observe(const Scenario& scenario)
{
    StreamingDetectorConfig config;
    config.sampleRate = scenario.rate;
    Detector detector;
    detector.prepare(config);
    const auto signal = render(scenario);
    Observed observed;
    std::array<OnsetEvent, 8> events {};
    std::size_t offset = 0;
    while (offset < signal.size())
    {
        const auto wanted = offset == 0 ? detector.windowSamples() : detector.hopSamples();
        const auto count = std::min(wanted, signal.size() - offset);
        const float* input[] { signal.data() + offset };
        const auto found = detector.process(input, 1, count, events);
        observed.events.insert(observed.events.end(), events.begin(),
                               events.begin() + static_cast<std::ptrdiff_t>(found));
        offset += count;
        if (count == wanted)
            observed.flux.emplace_back(static_cast<std::int64_t>(offset), detector.lastFlux());
    }
    return observed;
}

void write(const std::vector<Scenario>& all)
{
    std::FILE* events = std::fopen((directory + "/events.csv").c_str(), "w");
    std::FILE* flux = std::fopen((directory + "/flux.csv").c_str(), "w");
    REQUIRE(events != nullptr);
    REQUIRE(flux != nullptr);
    std::fprintf(events, "scenario,id,onset_sample,decision_ready_sample,confidence\n");
    std::fprintf(flux, "scenario,frame_end_sample,flux\n");
    for (const auto& scenario : all)
    {
        const auto observed = observe<StreamingDetector>(scenario);
        for (const auto& event : observed.events)
            std::fprintf(events, "%s,%llu,%lld,%lld,%.9g\n", scenario.name.c_str(),
                         static_cast<unsigned long long>(event.id), static_cast<long long>(event.onsetSample),
                         static_cast<long long>(event.decisionReadySample), static_cast<double>(event.confidence));
        for (const auto& [end, value] : observed.flux)
            std::fprintf(flux, "%s,%lld,%.9g\n", scenario.name.c_str(), static_cast<long long>(end),
                         static_cast<double>(value));
    }
    std::fclose(events);
    std::fclose(flux);
}

} // namespace

// Positions and ids must match exactly. Confidence and flux carry a small
// tolerance so another platform's libm (sin, exp, log1p) can pass; on this
// platform they match to the printed digit.
TEMPLATE_TEST_CASE("The detector reproduces the contract vectors", "[contract]", BEAT_LEVELER_DETECTORS)
{
    const auto all = scenarios();
    REQUIRE(all.size() >= 6);
    if (std::getenv("BEAT_LEVELER_WRITE_VECTORS") != nullptr)
    {
        write(all);
        SKIP("Wrote events.csv and flux.csv from the C++ detector");
    }

    std::map<std::string, std::vector<std::vector<std::string>>> expectedEvents, expectedFlux;
    for (auto& row : readCsv(directory + "/events.csv"))
        expectedEvents[row[0]].push_back(row);
    for (auto& row : readCsv(directory + "/flux.csv"))
        expectedFlux[row[0]].push_back(row);

    for (const auto& scenario : all)
    {
        INFO(scenario.name);
        const auto observed = observe<TestType>(scenario);
        const auto& events = expectedEvents[scenario.name];
        REQUIRE(observed.events.size() == events.size());
        CHECK(events.size() == scenario.hits.size());
        for (std::size_t index = 0; index < events.size(); ++index)
        {
            const auto& event = observed.events[index];
            INFO("event " << index);
            CHECK(event.id == std::stoull(events[index][1]));
            CHECK(event.onsetSample == std::stoll(events[index][2]));
            CHECK(event.decisionReadySample == std::stoll(events[index][3]));
            CHECK(std::abs(event.confidence - std::stof(events[index][4])) <= 1.0e-5f);
        }
        const auto& flux = expectedFlux[scenario.name];
        REQUIRE(observed.flux.size() == flux.size());
        std::size_t differing = 0;
        for (std::size_t index = 0; index < flux.size(); ++index)
        {
            const auto expected = std::stof(flux[index][2]);
            differing += observed.flux[index].first != std::stoll(flux[index][1])
                         || std::abs(observed.flux[index].second - expected) > 1.0e-5f * std::max(1.0f, expected);
        }
        CHECK(differing == 0);
    }
}
