// CQTProcessor used outside a pipeline, as FundamentalMap uses it: the network's settings give its 223 bins, and
// stages on different threads don't disturb each other.
#include "../src/Analysis/AnalysisPipeline.h"
#include "../src/Analysis/AudioFrame.h"
#include "../src/Analysis/Stages/CQTProcessor.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <thread>
#include <vector>

namespace
{
	constexpr int SAMPLE_RATE = 8000;
	constexpr int FRAME_LENGTH = 8192;

	// An A minor triad, one frame long.
	kfr::univector<float> Chord()
	{
		kfr::univector<float> samples(FRAME_LENGTH);
		for (int n = 0; n < FRAME_LENGTH; n++)
		{
			const double time = n / (double)SAMPLE_RATE;
			samples[n] = (float)(std::sin(2.0 * std::numbers::pi * 220.0 * time)
				+ 0.5 * std::sin(2.0 * std::numbers::pi * 261.63 * time)
				+ 0.25 * std::sin(2.0 * std::numbers::pi * 329.63 * time));
		}
		return samples;
	}
}

// A new stage with the network's settings, apart from the window, run `repeats` times on the same samples.
// Returns the last run's magnitudes.
static std::vector<float> RunNewStage(const kfr::univector<float>& samples, const std::string& window, int repeats)
{
	Adagio::CQTProcessor stage;
	stage.ApplySettings(nlohmann::json{
		{ "WINDOW", window },{ "MIN_FREQ", 55.0f },{ "MAX_FREQ", 4000.0f },
		{ "BINS_PER_OCTAVE", "36" },{ "FILTER_SCALE", 1.0f },{ "HIGH_FREQ_SMOOTHING", 0.0f } });

	Adagio::AudioFrame frame;
	frame.SampleRate = SAMPLE_RATE;
	Adagio::AnalysisContext context{ frame };
	context.Samples = samples;
	for (int repeat = 0; repeat < repeats; repeat++)
		stage.Execute(&context);
	return std::vector<float>(context.Magnitudes.begin(), context.Magnitudes.end());
}

// The largest difference between two spectra, as a fraction of the expected one's peak.
static float LargestDifference(const std::vector<float>& actual, const std::vector<float>& expected)
{
	REQUIRE(actual.size() == expected.size());
	REQUIRE(!expected.empty());
	float largest = 0.0f;
	for (size_t bin = 0; bin < expected.size(); bin++)
		largest = std::max(largest, std::abs(actual[bin] - expected[bin]));
	return largest / *std::max_element(expected.begin(), expected.end());
}

TEST_CASE("CQTProcessor: the network's settings give its 223 bins")
{
	CHECK(RunNewStage(Chord(), "Hann", 1).size() == 223);
}

TEST_CASE("CQTProcessor: stages on two threads with different windows don't disturb each other")
{
	const kfr::univector<float> samples = Chord();
	const std::vector<float> expectedHann = RunNewStage(samples, "Hann", 1);
	const std::vector<float> expectedHamming = RunNewStage(samples, "Hamming", 1);

	// Each thread makes its own stage, so their kernels are built at the same time too.
	std::vector<float> hann, hamming;
	{
		std::jthread first([&]() { hann = RunNewStage(samples, "Hann", 50); });
		std::jthread second([&]() { hamming = RunNewStage(samples, "Hamming", 50); });
	}   // both joined here
	CHECK(LargestDifference(hann, expectedHann) < 1e-5f);
	CHECK(LargestDifference(hamming, expectedHamming) < 1e-5f);
}