// NeuralHarmonicSuppressor on hand-built spectra, with maps that give every bin the same share. The axis is the
// constantQ pipeline's, 36 bins an octave from C2, so C3 is bin 36 and its 3rd harmonic (G4) bin 93.
#include "../src/Analysis/AnalysisPipeline.h"
#include "../src/Analysis/AudioFrame.h"
#include "../src/Analysis/FrequencyAxis.h"
#include "../src/Analysis/Neural/FundamentalMap.h"
#include "../src/Analysis/OfflineAnalyser.h"
#include "../src/Analysis/Stages/NeuralHarmonicSuppressor.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string_view>
#include <vector>

namespace
{
	using Adagio::FundamentalMap;
	using Adagio::OfflineAnalyser;

	constexpr int BINS_PER_OCTAVE = 36;
	constexpr int BIN_COUNT = 6 * BINS_PER_OCTAVE + 1;      // C2 to C8
	constexpr int C3_BIN = 36;
	constexpr int C3_THIRD_HARMONIC_BIN = 93;                // round(36 + 36·log2 3)
	constexpr int C4_BIN = 72;                               // C3's octave
	constexpr float FLOOR = 0.001f;

	float C2Hz()
	{
		return 440.0f * std::pow(2.0f, (36.0f - 69.0f) / 12.0f);
	}

	kfr::univector<float> Floor()
	{
		kfr::univector<float> spectrum(BIN_COUNT);
		std::fill(spectrum.begin(), spectrum.end(), FLOOR);
		return spectrum;
	}

	// A hill three bins wide with its top on a bin, the given height above the floor.
	void AddHill(kfr::univector<float>& spectrum, int topBin, float height)
	{
		spectrum[topBin - 1] = FLOOR + 0.6f * height;
		spectrum[topBin] = FLOOR + height;
		spectrum[topBin + 1] = FLOOR + 0.6f * height;
	}

	// C3 and its 3rd harmonic at a third of its height.
	kfr::univector<float> RootAndThirdHarmonic()
	{
		kfr::univector<float> spectrum = Floor();
		AddHill(spectrum, C3_BIN, 1.0f);
		AddHill(spectrum, C3_THIRD_HARMONIC_BIN, 1.0f / 3.0f);
		return spectrum;
	}

	kfr::univector<float> Suppress(const kfr::univector<float>& spectrum, const OfflineAnalyser* offlineAnalyser,
		const nlohmann::json& settings = nlohmann::json::object())
	{
		Adagio::AudioFrame frame;
		frame.SampleRate = 8000;
		frame.Timestamp = 1.0;
		frame.OfflineAnalyser = offlineAnalyser;
		Adagio::PersistentData persistent;
		Adagio::AnalysisContext context{ frame, &persistent };
		context.FreqAxis = std::make_unique<Adagio::LogFrequencyAxis>(C2Hz(), BINS_PER_OCTAVE);
		context.Magnitudes = spectrum;

		Adagio::NeuralHarmonicSuppressor stage;
		stage.ApplySettings(settings);    // keys left out take the stage's defaults
		stage.Execute(&context);
		REQUIRE(context.Magnitudes.size() == spectrum.size());
		return context.Magnitudes;
	}

	// An analyser holding a map that gives every bin the same share. With no track open it keeps the map and runs nothing.
	std::unique_ptr<OfflineAnalyser> UniformMap(float share)
	{
		auto map = std::make_unique<FundamentalMap>();
		map->BuildUniform(2.0, share);
		auto offlineAnalyser = std::make_unique<OfflineAnalyser>();
		offlineAnalyser->Add(std::move(map));
		return offlineAnalyser;
	}

	// Compared value by value: kfr's own == builds an expression rather than answering true or false.
	bool Same(const kfr::univector<float>& a, const kfr::univector<float>& b)
	{
		return std::ranges::equal(a, b);
	}

	// How much of a hill's height above the floor is left.
	float HeightLeft(const kfr::univector<float>& before, const kfr::univector<float>& after, int bin)
	{
		return (after[bin] - FLOOR) / (before[bin] - FLOOR);
	}
}

TEST_CASE("the neural suppressor asks for a map")
{
	// AnalysisService has the offline analyser build the map only for a pipeline with a stage that asks for one.
	CHECK(Adagio::NeuralHarmonicSuppressor{}.RequiredOfflineAnalysis() == std::vector<std::string_view>{ FundamentalMap::Name });
}

TEST_CASE("the neural suppressor changes nothing without a map, or at strength 0")
{
	const kfr::univector<float> spectrum = RootAndThirdHarmonic();
	CHECK(Same(Suppress(spectrum, nullptr), spectrum));

	const OfflineAnalyser withoutMap;
	CHECK(Same(Suppress(spectrum, &withoutMap), spectrum));

	const auto noneFundamental = UniformMap(0.0f);
	CHECK(Same(Suppress(spectrum, noneFundamental.get(), { { "STRENGTH", 0.0f } }), spectrum));
}

TEST_CASE("the neural suppressor lowers a 3rd harmonic by the map's share")
{
	const kfr::univector<float> spectrum = RootAndThirdHarmonic();

	const auto noneFundamental = UniformMap(0.0f);
	kfr::univector<float> result = Suppress(spectrum, noneFundamental.get());
	CHECK(HeightLeft(spectrum, result, C3_THIRD_HARMONIC_BIN) == doctest::Approx(0.0f));
	CHECK(result[C3_BIN] == spectrum[C3_BIN]);                  // the root is never lowered

	// Above MASK_HIGH (0.3): kept whole.
	const auto mostlyFundamental = UniformMap(0.35f);
	CHECK(Same(Suppress(spectrum, mostlyFundamental.get()), spectrum));

	// Halfway between MASK_LOW (0.05) and MASK_HIGH: about half its height. 0.175 is stored as 45 / 255.
	const auto halfway = UniformMap(0.175f);
	result = Suppress(spectrum, halfway.get());
	CHECK(HeightLeft(spectrum, result, C3_THIRD_HARMONIC_BIN) == doctest::Approx(0.5f).epsilon(0.02));
}

TEST_CASE("the neural suppressor leaves a peak with no root below it, and octaves, alone")
{
	const auto noneFundamental = UniformMap(0.0f);

	kfr::univector<float> lonePeak = Floor();
	AddHill(lonePeak, C3_THIRD_HARMONIC_BIN, 0.5f);
	CHECK(Same(Suppress(lonePeak, noneFundamental.get()), lonePeak));

	// Octaves are suppressed by default (since 2026-12-13), so this half asks for them to be left alone.
	kfr::univector<float> rootAndOctave = Floor();
	AddHill(rootAndOctave, C3_BIN, 1.0f);
	AddHill(rootAndOctave, C4_BIN, 0.5f);
	CHECK(Same(Suppress(rootAndOctave, noneFundamental.get(), { { "SUPPRESS_OCTAVES", "No" } }), rootAndOctave));
}

TEST_CASE("the neural suppressor lowers octaves when told to, and nothing at 0 harmonics")
{
	const auto noneFundamental = UniformMap(0.0f);
	kfr::univector<float> rootAndOctave = Floor();
	AddHill(rootAndOctave, C3_BIN, 1.0f);
	AddHill(rootAndOctave, C4_BIN, 0.5f);
	const kfr::univector<float> result = Suppress(rootAndOctave, noneFundamental.get(), { { "SUPPRESS_OCTAVES", "Yes" } });
	CHECK(HeightLeft(rootAndOctave, result, C4_BIN) == doctest::Approx(0.0f));
	CHECK(result[C3_BIN] == rootAndOctave[C3_BIN]);

	const kfr::univector<float> spectrum = RootAndThirdHarmonic();
	CHECK(Same(Suppress(spectrum, noneFundamental.get(), { { "HARMONICS", 0 } }), spectrum));
}

TEST_CASE("the neural suppressor treats crossed mask settings as a step")
{
	const kfr::univector<float> spectrum = RootAndThirdHarmonic();
	const auto halfway = UniformMap(0.175f);
	const nlohmann::json crossed = { { "MASK_LOW", 0.2f },{ "MASK_HIGH", 0.1f } };
	const kfr::univector<float> result = Suppress(spectrum, halfway.get(), crossed);
	CHECK(HeightLeft(spectrum, result, C3_THIRD_HARMONIC_BIN) == doctest::Approx(0.0f));   // 0.175 is under 0.2
}