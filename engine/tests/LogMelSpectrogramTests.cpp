// LogMelSpectrogram against torchaudio's, on the fixture export.py wrote.
#include "../src/Analysis/Rhythm/LogMelSpectrogram.h"
#include "BeatFixture.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using Adagio::LogMelSpectrogram;

TEST_CASE("LogMelSpectrogram matches torchaudio on the fixture")
{
	const BeatFixture::Data& fixture = BeatFixture::Get();
	REQUIRE(LogMelSpectrogram::FrameCount(fixture.ShortAudio.size()) == fixture.ShortFrames);

	LogMelSpectrogram mel;
	std::vector<float> ours((size_t)fixture.ShortFrames * LogMelSpectrogram::BANDS);
	mel.Compute(fixture.ShortAudio, 0, fixture.ShortFrames, ours);

	float largest = 0.0f;
	for (size_t i = 0; i < ours.size(); i++)
		largest = std::max(largest, std::abs(ours[i] - fixture.ShortSpect[i]));
	MESSAGE("largest difference from torchaudio: " << largest);
	// The values run from 0 to about 8. kfr's FFT and torch's differ in the last bits, which log1p(1000 x) magnifies
	// near silence, so this is looser than the network's check.
	CHECK(largest < 2e-3f);
}

TEST_CASE("LogMelSpectrogram gives the same frames computed in pieces")
{
	const BeatFixture::Data& fixture = BeatFixture::Get();
	const int frames = fixture.ShortFrames;
	LogMelSpectrogram mel;
	std::vector<float> whole((size_t)frames * LogMelSpectrogram::BANDS);
	std::vector<float> pieces(whole.size());
	mel.Compute(fixture.ShortAudio, 0, frames, whole);
	// The first piece ends inside the track, the second starts in it and ends past the reflected edge.
	const int split = 37;
	mel.Compute(fixture.ShortAudio, 0, split, std::span<float>(pieces).first((size_t)split * LogMelSpectrogram::BANDS));
	mel.Compute(fixture.ShortAudio, split, frames, std::span<float>(pieces).subspan((size_t)split * LogMelSpectrogram::BANDS));
	CHECK(whole == pieces);
}

TEST_CASE("LogMelSpectrogram is zero for silence")
{
	const std::vector<float> silence(LogMelSpectrogram::SAMPLE_RATE, 0.0f);
	const int frames = LogMelSpectrogram::FrameCount(silence.size());
	CHECK(frames == 51);
	LogMelSpectrogram mel;
	std::vector<float> out((size_t)frames * LogMelSpectrogram::BANDS, -1.0f);
	mel.Compute(silence, 0, frames, out);
	CHECK(*std::max_element(out.begin(), out.end()) == 0.0f);
}