// BarTracker on activations with a known answer, and against dbn.py on the fixture.
#include "../src/Analysis/Rhythm/BarTracker.h"
#include "BeatFixture.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using Adagio::BarTracker;

namespace
{
	constexpr double FPS = 50.0;

	struct Activations
	{
		std::vector<float> Beat;
		std::vector<float> Downbeat;
	};

	// What a beat network gives for steady music: a peak on each beat, a downbeat peak on the first of each bar, a low
	// floor between, a little timing wobble and one missing downbeat in five. Deterministic, so a failure repeats.
	Activations Pulses(double bpm, int beatsPerBar, double seconds)
	{
		const int frames = (int)(seconds * FPS);
		Activations a{ std::vector<float>(frames, 0.02f), std::vector<float>(frames, 0.01f) };
		int index = 0;
		for (double time = 0.5; time < seconds - 0.1; time += 60.0 / bpm, index++)
		{
			const double wobble = 0.012 * std::sin(index * 2.3);
			const int frame = std::clamp((int)std::lround((time + wobble) * FPS), 0, frames - 1);
			a.Beat[frame] = 0.9f;
			if (frame > 0)
				a.Beat[frame - 1] = std::max(a.Beat[frame - 1], 0.3f);
			if (index % beatsPerBar == 0 && index % (5 * beatsPerBar) != 2 * beatsPerBar)
				a.Downbeat[frame] = 0.8f;
		}
		return a;
	}

	double MedianBpm(const std::vector<double>& times)
	{
		std::vector<double> gaps;
		for (size_t i = 1; i < times.size(); i++)
			gaps.push_back(times[i] - times[i - 1]);
		std::nth_element(gaps.begin(), gaps.begin() + gaps.size() / 2, gaps.end());
		return 60.0 / gaps[gaps.size() / 2];
	}

	// Every downbeat is followed by 2, 3 ... beatsPerBar, then the next downbeat.
	bool CountsBars(const BarTracker::Result& result)
	{
		for (size_t i = 1; i < result.BeatNumbers.size(); i++)
			if (result.BeatNumbers[i] != result.BeatNumbers[i - 1] % result.BeatsPerBar + 1)
				return false;
		return true;
	}
}

TEST_CASE("BarTracker finds the meter and tempo of steady pulses")
{
	struct Case { double Bpm; int BeatsPerBar; };
	for (const Case c : { Case{ 120, 4 }, Case{ 96, 3 }, Case{ 150, 3 }, Case{ 72, 4 }, Case{ 180, 4 } })
	{
		CAPTURE(c.Bpm);
		CAPTURE(c.BeatsPerBar);
		const Activations a = Pulses(c.Bpm, c.BeatsPerBar, 60.0);
		const BarTracker::Result result = BarTracker::Track(a.Beat, a.Downbeat, FPS, BarTracker::Settings{});
		CHECK(result.BeatsPerBar == c.BeatsPerBar);
		CHECK(MedianBpm(result.Times) == doctest::Approx(c.Bpm).epsilon(0.03));
		CHECK(CountsBars(result));
		CHECK(result.Times.size() == result.BeatNumbers.size());
		CHECK(result.LogProbabilities.size() == 2);
	}
}

TEST_CASE("BarTracker keeps to the meter it is given")
{
	const Activations a = Pulses(96, 3, 60.0);
	BarTracker::Settings settings;
	settings.BeatsPerBar = { 4 };
	const BarTracker::Result result = BarTracker::Track(a.Beat, a.Downbeat, FPS, settings);
	CHECK(result.BeatsPerBar == 4);
	CHECK(CountsBars(result));
}

TEST_CASE("BarTracker keeps to the tempo range it is given")
{
	// 120 BPM pulses tracked between 50 and 100 BPM: every other pulse, at 60.
	const Activations a = Pulses(120, 4, 60.0);
	BarTracker::Settings settings;
	settings.MinBpm = 50.0;
	settings.MaxBpm = 100.0;
	const BarTracker::Result result = BarTracker::Track(a.Beat, a.Downbeat, FPS, settings);
	CHECK(MedianBpm(result.Times) == doctest::Approx(60.0).epsilon(0.03));
}

TEST_CASE("BarTracker returns nothing for no input")
{
	const std::vector<float> empty, one(1, 0.5f);
	const BarTracker::Result none = BarTracker::Track(empty, empty, FPS, BarTracker::Settings{});
	CHECK(none.BeatsPerBar == 0);
	CHECK(none.Times.empty());
	CHECK(BarTracker::Track(one, one, FPS, BarTracker::Settings{}).Times.empty());
}

TEST_CASE("BarTracker matches dbn.py on the fixture")
{
	const BeatFixture::Data& fixture = BeatFixture::Get();
	std::vector<float> beat(fixture.Frames), downbeat(fixture.Frames);
	for (int frame = 0; frame < fixture.Frames; frame++)
	{
		beat[frame] = 1.0f / (1.0f + std::exp(-fixture.Logits[(size_t)frame * 2]));
		downbeat[frame] = 1.0f / (1.0f + std::exp(-fixture.Logits[(size_t)frame * 2 + 1]));
	}
	const BarTracker::Result result = BarTracker::Track(beat, downbeat, FPS, BarTracker::Settings{});
	CHECK(result.BeatsPerBar == fixture.BeatsPerBar);
	CHECK(result.Frames == fixture.BeatFrames);
	CHECK(result.BeatNumbers == fixture.BeatNumbers);
}