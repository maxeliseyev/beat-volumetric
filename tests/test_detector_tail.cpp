// The detector fires once per hit on a ringing low tone (kick, tom), and still
// finds quiet hits next to loud ones. Before 0.15.2 the rectified tail of a
// low tone repeated every few frames, each repeat looked like a new attack
// against the previous frame, and the detector fired again as soon as the
// refractory interval ended. Those false events then blocked real hits: a 50 Hz
// kick with a 150 ms decay was found once in eight hits, among 22 false events.
// A tail whose flux is zero every other frame also pulled the median threshold
// to zero.

#include "Implementations.h"

#include <catch2/catch_template_test_macros.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <random>
#include <sstream>
#include <string>
#include <vector>

using namespace beat::leveler;

namespace
{

struct Hit
{
    double seconds = 0.0;
    double level = 0.0;
    bool noise = false;
};

struct Tone
{
    double hz = 70.0;
    double decaySeconds = 0.06;
    double click = 0.0;
};

std::vector<Hit> every(double period, int count, double level, bool noise = false)
{
    std::vector<Hit> hits;
    for (int index = 0; index < count; ++index)
        hits.push_back({ 0.5 + index * period, level, noise });
    return hits;
}

// Each hit rings to the end of the signal, so no tail is cut off into a click.
std::vector<float> render(const std::vector<Hit>& hits, const Tone& tone, double rate, double seconds)
{
    std::vector<float> signal(static_cast<std::size_t>(rate * seconds), 0.0f);
    std::mt19937 random(11);
    std::uniform_real_distribution<float> uniform(-1.0f, 1.0f);
    for (const auto& hit : hits)
    {
        const auto start = static_cast<std::size_t>(rate * hit.seconds);
        for (auto index = start; index < signal.size(); ++index)
        {
            const auto time = static_cast<double>(index - start) / rate;
            const auto value
                = hit.noise ? (0.7 * uniform(random) + 0.3 * std::sin(2.0 * std::numbers::pi * 200.0 * time))
                                  * std::exp(-time / 0.04)
                            : std::sin(2.0 * std::numbers::pi * tone.hz * time) * std::exp(-time / tone.decaySeconds)
                                  + tone.click * uniform(random) * std::exp(-time / 0.003);
            signal[index] += static_cast<float>(hit.level * value);
        }
    }
    return signal;
}

template <typename Detector>
std::vector<std::int64_t> detect(const std::vector<float>& signal, double rate, std::size_t block)
{
    StreamingDetectorConfig config;
    config.sampleRate = rate;
    Detector detector;
    detector.prepare(config);
    std::vector<std::int64_t> onsets;
    std::array<OnsetEvent, 32> events {};
    for (std::size_t offset = 0; offset < signal.size(); offset += block)
    {
        const auto count = std::min(block, signal.size() - offset);
        const float* channels[] { signal.data() + offset };
        const auto found = detector.process(channels, 1, count, events);
        for (std::size_t index = 0; index < found; ++index)
            onsets.push_back(events[index].onsetSample);
    }
    return onsets;
}

// Every hit found once, 5 ms before to 25 ms after its start (the onset is the
// peak of the frame), and nothing else; otherwise what went wrong.
std::string mismatch(const std::vector<Hit>& hits, const std::vector<std::int64_t>& onsets, double rate)
{
    std::ostringstream report;
    std::vector<bool> found(hits.size(), false);
    for (const auto onset : onsets)
    {
        const auto seconds = static_cast<double>(onset) / rate;
        bool matched = false;
        for (std::size_t index = 0; index < hits.size() && !matched; ++index)
        {
            if (!found[index] && seconds >= hits[index].seconds - 0.005 && seconds <= hits[index].seconds + 0.025)
                found[index] = matched = true;
        }
        if (!matched)
            report << "extra event at " << 1000.0 * seconds << " ms; ";
    }
    for (std::size_t index = 0; index < hits.size(); ++index)
        if (!found[index])
            report << "missed hit at " << 1000.0 * hits[index].seconds << " ms; ";
    return report.str();
}

} // namespace

TEMPLATE_TEST_CASE("A ringing low tone fires the detector once per hit", "[detector]", BEAT_LEVELER_DETECTORS)
{
    struct Case
    {
        const char* name;
        Tone tone;
        std::vector<Hit> hits;
    };
    const std::vector<Case> cases {
        { "kick 70 Hz, 60 ms decay, every 250 ms", { 70.0, 0.06, 0.0 }, every(0.25, 12, 0.8) },
        { "kick 70 Hz with a click", { 70.0, 0.06, 0.3 }, every(0.25, 12, 0.8) },
        { "kick 50 Hz, 150 ms decay, every 500 ms", { 50.0, 0.15, 0.2 }, every(0.5, 8, 0.8) },
        { "kick 70 Hz, one per second", { 70.0, 0.06, 0.0 }, every(1.0, 5, 0.8) },
        { "tom 120 Hz, 120 ms decay, every 400 ms", { 120.0, 0.12, 0.2 }, every(0.4, 8, 0.7) },
        { "tom 90 Hz, 200 ms decay, every 300 ms", { 90.0, 0.2, 0.2 }, every(0.3, 10, 0.7) },
        { "tom 160 Hz, 150 ms decay, every 350 ms", { 160.0, 0.15, 0.2 }, every(0.35, 10, 0.7) },
        { "kick 45 Hz, 300 ms decay, every 600 ms", { 45.0, 0.3, 0.2 }, every(0.6, 6, 0.8) },
    };
    for (const auto rate : { 44100.0, 48000.0, 88200.0, 96000.0, 192000.0 })
    {
        for (const auto& test : cases)
        {
            INFO(test.name << " at " << rate << " Hz");
            const auto signal = render(test.hits, test.tone, rate, test.hits.back().seconds + 1.0);
            CHECK(mismatch(test.hits, detect<TestType>(signal, rate, 256), rate) == std::string {});
        }
    }
}

// At 48 kHz. At 44.1 kHz the ghost note is found too, but placed up to 13 ms
// early: the onset is the loudest sample of the frame, and on a kick tail that
// is the kick. Onset timing is a separate known limit.
TEMPLATE_TEST_CASE("Quiet hits next to loud ones are still found", "[detector]", BEAT_LEVELER_DETECTORS)
{
    constexpr double rate = 48000.0;
    std::vector<Hit> ghosts;
    for (int bar = 0; bar < 8; ++bar)
    {
        ghosts.push_back({ 0.5 + bar * 0.5, 0.8, false });
        ghosts.push_back({ 0.5 + bar * 0.5 + 0.125, 0.8 * std::pow(10.0, -24.0 / 20.0), true });
    }
    std::vector<Hit> decrescendo;
    for (int index = 0; index < 12; ++index)
        decrescendo.push_back({ 0.5 + index * 0.25, 0.8 * std::pow(10.0, -3.0 * index / 20.0), true });
    std::vector<Hit> loudQuiet;
    for (int bar = 0; bar < 8; ++bar)
    {
        loudQuiet.push_back({ 0.5 + bar * 0.5, 0.8, false });
        loudQuiet.push_back({ 0.5 + bar * 0.5 + 0.25, 0.1, false });
    }

    const Tone kick { 60.0, 0.08, 0.2 };
    SECTION("a ghost note 24 dB down, 125 ms after a kick")
    {
        CHECK(mismatch(ghosts, detect<TestType>(render(ghosts, kick, rate, 5.0), rate, 256), rate) == std::string {});
    }
    SECTION("a snare fading by 3 dB a hit to -33 dB")
    {
        CHECK(mismatch(decrescendo, detect<TestType>(render(decrescendo, kick, rate, 4.0), rate, 256), rate) == std::string {});
    }
    SECTION("a kick 18 dB down between loud kicks")
    {
        const Tone soft { 55.0, 0.1, 0.2 };
        CHECK(mismatch(loudQuiet, detect<TestType>(render(loudQuiet, soft, rate, 5.0), rate, 256), rate) == std::string {});
    }
}

TEMPLATE_TEST_CASE("The detector's reference frames do not depend on host blocks", "[detector]", BEAT_LEVELER_DETECTORS)
{
    constexpr double rate = 48000.0;
    const auto hits = every(0.5, 6, 0.8);
    const auto signal = render(hits, { 50.0, 0.15, 0.2 }, rate, 4.0);
    const auto whole = detect<TestType>(signal, rate, 1);
    CHECK(whole == detect<TestType>(signal, rate, 127));
    CHECK(whole == detect<TestType>(signal, rate, 4096));
    CHECK(whole.size() == hits.size());
}
