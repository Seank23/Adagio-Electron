// HarmonicNN against PyTorch, on the fixture export.py wrote: a synthetic clip's CQT and the network's answers for it.
#include "../src/Analysis/Neural/HarmonicNN.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace Adagio
{
	extern const unsigned char HarmonicNNModel[];
	extern const std::size_t HarmonicNNModelSize;
}

namespace
{
	using Adagio::HarmonicNN;
	constexpr int BINS = HarmonicNN::NUM_BINS;

	struct Fixture
	{
		int NumFrames = 0;
		std::vector<float> Magnitudes;        // [frame][bin]
		std::vector<float> ExpectedShares;    // [frame][bin], from PyTorch
	};

	std::vector<unsigned char> ReadFile(const std::string& path)
	{
		std::ifstream file(path, std::ios::binary);
		REQUIRE_MESSAGE(file.good(), "can't open " << path << ": run export.py first");
		return { std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() };
	}

	Fixture LoadFixture()
	{
		const std::vector<unsigned char> bytes = ReadFile(ADAGIO_TEST_DATA_DIR "/harmonics-v2-dense.fixture.bin");
		REQUIRE(bytes.size() >= 16);
		REQUIRE(std::memcmp(bytes.data(), "AHF1", 4) == 0);
		uint32_t versionFramesBins[3];
		std::memcpy(versionFramesBins, bytes.data() + 4, sizeof(versionFramesBins));
		REQUIRE(versionFramesBins[0] == 1);
		REQUIRE(versionFramesBins[2] == BINS);

		Fixture fixture;
		fixture.NumFrames = (int)versionFramesBins[1];
		const size_t count = (size_t)fixture.NumFrames * BINS;
		REQUIRE(bytes.size() == 16 + 2 * count * sizeof(float));
		fixture.Magnitudes.resize(count);
		fixture.ExpectedShares.resize(count);
		std::memcpy(fixture.Magnitudes.data(), bytes.data() + 16, count * sizeof(float));
		std::memcpy(fixture.ExpectedShares.data(), bytes.data() + 16 + count * sizeof(float), count * sizeof(float));
		return fixture;
	}

	// What Run needs, worked out from magnitudes the way FundamentalMap does it.
	void PrepareInputs(const Fixture& fixture, std::vector<float>& spectrumDb, std::vector<float>& levels)
	{
		spectrumDb.resize(fixture.Magnitudes.size());
		std::vector<float> loudestBinDb(fixture.NumFrames);
		for (int frame = 0; frame < fixture.NumFrames; frame++)
		{
			const size_t offset = (size_t)frame * BINS;
			loudestBinDb[frame] = HarmonicNN::ToDb(
				std::span(fixture.Magnitudes).subspan(offset, BINS),
				std::span(spectrumDb).subspan(offset, BINS));
		}
		levels = HarmonicNN::LoudnessLevels(loudestBinDb);
	}

	float LargestDifference(const std::vector<float>& a, const std::vector<float>& b)
	{
		float largest = 0.0f;
		for (size_t i = 0; i < a.size(); i++)
			largest = std::max(largest, std::abs(a[i] - b[i]));
		return largest;
	}
}

TEST_CASE("the harmonic network gives PyTorch's answers")
{
	const Fixture fixture = LoadFixture();
	std::vector<float> spectrumDb, levels;
	PrepareInputs(fixture, spectrumDb, levels);

	const HarmonicNN network;
	std::vector<float> shares(fixture.Magnitudes.size());
	network.Run(spectrumDb, levels, 0, fixture.NumFrames, shares);

	// /fp:fast and a different order of additions rule out an exact match.
	const float difference = LargestDifference(shares, fixture.ExpectedShares);
	MESSAGE("largest difference from PyTorch: ", difference);
	CHECK(difference < 1e-4f);
}

TEST_CASE("the harmonic network gives the same answers in chunks as in one run")
{
	const Fixture fixture = LoadFixture();
	std::vector<float> spectrumDb, levels;
	PrepareInputs(fixture, spectrumDb, levels);

	const HarmonicNN network;
	std::vector<float> whole(fixture.Magnitudes.size());
	network.Run(spectrumDb, levels, 0, fixture.NumFrames, whole);

	std::vector<float> chunked(fixture.Magnitudes.size());
	constexpr int CHUNK_FRAMES = 128;
	for (int first = 0; first < fixture.NumFrames; first += CHUNK_FRAMES)
	{
		const int count = std::min(CHUNK_FRAMES, fixture.NumFrames - first);
		network.Run(spectrumDb, levels, first, count, std::span(chunked).subspan((size_t)first * BINS, (size_t)count * BINS));
	}
	CHECK(LargestDifference(whole, chunked) < 1e-5f);
}

TEST_CASE("a damaged harmonic network model is refused")
{
	const std::vector<unsigned char> model(Adagio::HarmonicNNModel, Adagio::HarmonicNNModel + Adagio::HarmonicNNModelSize);
	CHECK_NOTHROW(HarmonicNN{ model });

	CHECK_THROWS_AS(HarmonicNN{ std::span(model).first(8) }, std::runtime_error);                 // cut short in the header
	CHECK_THROWS_AS(HarmonicNN{ std::span(model).first(model.size() - 4) }, std::runtime_error);   // one float missing

	std::vector<unsigned char> newerFormat = model;
	newerFormat[4] = 2;
	CHECK_THROWS_AS(HarmonicNN{ newerFormat }, std::runtime_error);
}