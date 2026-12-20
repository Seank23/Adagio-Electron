// FundamentalMap on generated tones. HarmonicNetTests checks the network's exact answers; these check the map around
// it: the edges of a track, the frequency range, that a harmonic reads lower than its root, and the run's end.
#include "../src/Analysis/Neural/FundamentalMap.h"

#include <doctest/doctest.h>

#include <chrono>
#include <cmath>
#include <numbers>
#include <span>
#include <stop_token>
#include <vector>

namespace
{
	using Adagio::FundamentalMap;

	// A note with eight partials, each at 1/k of the first's level, at the map's 8 kHz.
	std::vector<float> HarmonicTone(float hz, double seconds)
	{
		std::vector<float> samples((size_t)(seconds * FundamentalMap::SAMPLE_RATE));
		for (size_t n = 0; n < samples.size(); n++)
		{
			const double time = (double)n / FundamentalMap::SAMPLE_RATE;
			double value = 0.0;
			for (int partial = 1; partial <= 8; partial++)
				value += std::sin(2.0 * std::numbers::pi * partial * hz * time) / partial;
			samples[n] = (float)(0.2 * value);
		}
		return samples;
	}

	// What OfflineAnalyser does with a processor: run it, then tell it the run has ended.
	void RunToEnd(FundamentalMap& map, const std::vector<float>& samples)
	{
		map.Run(std::span<const float>(samples.data(), samples.size()), {});
		map.OnRunEnded("");
	}
}

TEST_CASE("a fundamental map builds for an empty track, a short one and silence")
{
	for (size_t length : { (size_t)0, (size_t)1000, (size_t)(5 * FundamentalMap::SAMPLE_RATE) })
	{
		FundamentalMap map;
		RunToEnd(map, std::vector<float>(length, 0.0f));
		CHECK(map.Covers(0.0));
		CHECK(map.Covers(1000.0));             // past the end reads the last frame
		const float share = map.At(0.0, 440.0f);
		CHECK(share >= 0.0f);
		CHECK(share <= 1.0f);
	}
}

TEST_CASE("a fundamental map rates a note's root above its 3rd harmonic")
{
	const float c3 = 130.81f;
	FundamentalMap map;
	RunToEnd(map, HarmonicTone(c3, 10.0));
	const float atRoot = map.At(5.0, c3);
	const float atThirdHarmonic = map.At(5.0, 3.0f * c3);    // G4
	MESSAGE("root ", atRoot, ", 3rd harmonic ", atThirdHarmonic);
	CHECK(atRoot > 0.5f);
	CHECK(atThirdHarmonic < atRoot);
}

TEST_CASE("a fundamental map leaves frequencies outside its range alone")
{
	FundamentalMap map;
	map.BuildUniform(3.0, 0.0f);
	CHECK(map.At(1.0, 440.0f) == 0.0f);
	CHECK(map.At(1.0, 30.0f) == 1.0f);       // below 55 Hz
	CHECK(map.At(1.0, 5000.0f) == 1.0f);     // above 4 kHz
}

TEST_CASE("a fundamental map covers nothing until it has run, and all of a stopped run once it has ended")
{
	FundamentalMap map;
	CHECK_FALSE(map.Covers(0.0));

	// Stopped before any work, as OfflineAnalyser::Close stops it.
	const std::vector<float> samples = HarmonicTone(220.0f, 2.0);
	std::stop_source stopSource;
	stopSource.request_stop();
	map.Run(std::span<const float>(samples.data(), samples.size()), stopSource.get_token());
	CHECK_FALSE(map.Covers(1.0));

	// What the run left unfinished is released as all notes, so a waiter goes on and every peak is kept.
	map.OnRunEnded("stopped");
	map.WaitFor(1.0);
	CHECK(map.Covers(1.0));
	CHECK(map.At(1.0, 440.0f) == 1.0f);
}

// Skipped in the normal run. Run it with: AdagioTests --no-skip -tc="*time to build*"
TEST_CASE("time to build a minute's fundamental map" * doctest::skip())
{
	const std::vector<float> minute = HarmonicTone(220.0f, 60.0);
	const auto started = std::chrono::steady_clock::now();
	FundamentalMap map;
	RunToEnd(map, minute);
	const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
	MESSAGE("a minute of audio took ", seconds, " s");
}
