// T11: RubberBand releases its start delay only after a final process() call.
#include "../src/Core/TimeProcessor.h"
#include "../src/Buffers/RingBuffer.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace
{
	constexpr int SAMPLE_RATE = 44100;
	constexpr int CHANNELS = 2;
	constexpr size_t BLOCK_FRAMES = 512;
	// Only stops a regression from spinning forever.
	constexpr int MAX_BLOCKS = 1000;

	void WriteTone(Adagio::RingBuffer<float>& buffer, size_t frames)
	{
		std::vector<float> samples(frames * CHANNELS);
		for (size_t i = 0; i < frames; ++i)
		{
			const float value = 0.5f * static_cast<float>(std::sin(2.0 * 3.141592653589793 * 440.0 * static_cast<double>(i) / SAMPLE_RATE));
			for (int ch = 0; ch < CHANNELS; ++ch)
				samples[i * CHANNELS + ch] = value;
		}
		REQUIRE(buffer.Write(samples.data(), samples.size()) == samples.size());
	}

	size_t CapacityFor(double seconds)
	{
		return static_cast<size_t>(seconds * SAMPLE_RATE * CHANNELS);
	}

	constexpr size_t CLICK_SPACING = SAMPLE_RATE / 4;
	constexpr int CLICK_HALF_WIDTH = 30;
	constexpr double MAX_ERROR_MS = 8.0;

	// Clicks centred on every multiple of CLICK_SPACING, for the track's frames [first, first + frames).
	void WriteClicks(Adagio::RingBuffer<float>& buffer, size_t first, size_t frames)
	{
		std::vector<float> samples(frames * CHANNELS, 0.0f);
		for (size_t i = 0; i < frames; ++i)
		{
			const size_t phase = (first + i) % CLICK_SPACING;
			const int offset = phase > CLICK_SPACING / 2 ? (int)phase - (int)CLICK_SPACING : (int)phase;
			if (first + i < CLICK_SPACING / 2 || std::abs(offset) > CLICK_HALF_WIDTH)
				continue;
			const double value = 0.9 * std::cos(offset * 0.35) * (1.0 - std::abs(offset) / (CLICK_HALF_WIDTH + 1.0));
			for (int ch = 0; ch < CHANNELS; ++ch)
				samples[i * CHANNELS + ch] = (float)value;
		}
		REQUIRE(buffer.Write(samples.data(), samples.size()) == samples.size());
	}

	// Plays outputSeconds and checks each click is heard where the processor says the track is.
	void CheckClicks(Adagio::TimeProcessor& processor, float speed, double outputSeconds)
	{
		CAPTURE(speed);
		processor.SetSpeed(speed);

		std::vector<float> heard;
		std::vector<double> positions;
		std::vector<float> output(BLOCK_FRAMES * CHANNELS);
		while (heard.size() < (size_t)(outputSeconds * SAMPLE_RATE))
		{
			const Adagio::ProcessAudioResult result = processor.ProcessAudio(output.data(), output.size(), false);
			REQUIRE(result.FramesProduced == BLOCK_FRAMES);
			for (size_t i = 0; i < BLOCK_FRAMES; ++i)
			{
				heard.push_back(std::abs(output[i * CHANNELS]));
				positions.push_back(result.SourceStart + (double)i * speed);
			}
		}

		constexpr size_t PEAK_SEARCH = 1500;
		int clicks = 0;
		// A click cut off by the end of the segment has no peak to measure.
		for (size_t i = 0; i + PEAK_SEARCH < heard.size(); ++i)
		{
			if (heard[i] <= 0.2f)
				continue;
			const size_t peak = (size_t)(std::max_element(heard.begin() + i, heard.begin() + i + PEAK_SEARCH) - heard.begin());
			const double click = std::round(positions[peak] / CLICK_SPACING) * CLICK_SPACING;
			CHECK(std::abs(positions[peak] - click) * 1000.0 / SAMPLE_RATE < MAX_ERROR_MS);
			++clicks;
			i = peak + 2 * PEAK_SEARCH;
		}
		CHECK(clicks >= (int)(outputSeconds * speed * SAMPLE_RATE / CLICK_SPACING) - 1);
	}
}

TEST_CASE("T11: a stretched track drains once its source is exhausted")
{
	Adagio::RingBuffer<float> buffer(CapacityFor(5.0));
	Adagio::TimeProcessor processor;
	processor.Init(SAMPLE_RATE, CHANNELS, &buffer, BLOCK_FRAMES);
	processor.SetSpeed(0.5f);

	WriteTone(buffer, SAMPLE_RATE / 2);

	std::vector<float> output(BLOCK_FRAMES * CHANNELS);
	bool drained = false;
	int blocks = 0;
	while (!drained && blocks < MAX_BLOCKS)
	{
		drained = processor.ProcessAudio(output.data(), output.size(), true).Drained;
		++blocks;
	}

	CHECK(drained);
	CHECK(buffer.GetAvailableCount() == 0);
	// 43 blocks unstretched, about 86 at half speed; fewer than 60 means the stretch was cut short.
	CHECK(blocks > 60);

	const Adagio::ProcessAudioResult after = processor.ProcessAudio(output.data(), output.size(), true);
	CHECK(after.Drained);
	CHECK(after.FramesProduced == 0);
	CHECK(after.SourceEnd == after.SourceStart);
	bool silent = true;
	for (float sample : output)
		silent = silent && sample == 0.0f;
	CHECK(silent);
}

TEST_CASE("T11: an empty buffer is not the end while the feeder may still write")
{
	Adagio::RingBuffer<float> buffer(CapacityFor(5.0));
	Adagio::TimeProcessor processor;
	processor.Init(SAMPLE_RATE, CHANNELS, &buffer, BLOCK_FRAMES);
	processor.SetSpeed(0.5f);

	WriteTone(buffer, SAMPLE_RATE / 10);

	std::vector<float> output(BLOCK_FRAMES * CHANNELS);
	for (int blocks = 0; blocks < 40; ++blocks)
		CHECK_FALSE(processor.ProcessAudio(output.data(), output.size(), false).Drained);
	REQUIRE(buffer.GetAvailableCount() == 0);

	// A stretcher already sent its final block would refuse this and consume nothing.
	WriteTone(buffer, SAMPLE_RATE / 10);
	size_t framesProduced = 0;
	for (int blocks = 0; blocks < 10; ++blocks)
		framesProduced += processor.ProcessAudio(output.data(), output.size(), false).FramesProduced;
	CHECK(framesProduced > 0);
	CHECK(buffer.GetAvailableCount() < SAMPLE_RATE / 10 * CHANNELS);
}

// The underrun counter compares output with the request, not with the source
// frames played, which at 50% are half of every full callback.
TEST_CASE("a stretched callback with input to spare fills its output while playing less source")
{
	Adagio::RingBuffer<float> buffer(CapacityFor(5.0));
	Adagio::TimeProcessor processor;
	processor.Init(SAMPLE_RATE, CHANNELS, &buffer, BLOCK_FRAMES);
	processor.SetSpeed(0.5f);

	WriteTone(buffer, SAMPLE_RATE);

	std::vector<float> output(BLOCK_FRAMES * CHANNELS);
	double sourceEnd = 0.0;
	for (int blocks = 0; blocks < 20; ++blocks)
	{
		const Adagio::ProcessAudioResult result = processor.ProcessAudio(output.data(), output.size(), false);
		CHECK(result.FramesProduced == BLOCK_FRAMES);
		CHECK(result.SourceStart == sourceEnd);
		sourceEnd = result.SourceEnd;
	}
	CHECK(sourceEnd == 20 * BLOCK_FRAMES / 2);
}

TEST_CASE("T11: at 100% speed the end is the first short read of an exhausted source")
{
	Adagio::RingBuffer<float> buffer(CapacityFor(1.0));
	Adagio::TimeProcessor processor;
	processor.Init(SAMPLE_RATE, CHANNELS, &buffer, BLOCK_FRAMES);

	WriteTone(buffer, BLOCK_FRAMES + BLOCK_FRAMES / 2);

	std::vector<float> output(BLOCK_FRAMES * CHANNELS);
	const Adagio::ProcessAudioResult full = processor.ProcessAudio(output.data(), output.size(), true);
	CHECK(full.SourceEnd == BLOCK_FRAMES);
	CHECK(full.FramesProduced == BLOCK_FRAMES);
	CHECK_FALSE(full.Drained);

	const Adagio::ProcessAudioResult last = processor.ProcessAudio(output.data(), output.size(), true);
	CHECK(last.SourceEnd == BLOCK_FRAMES + BLOCK_FRAMES / 2);
	CHECK(last.Drained);
}

// Each speed change used to leave the position another 23 ms behind until the next seek.
TEST_CASE("the reported position stays with the audio through speed changes")
{
	Adagio::RingBuffer<float> buffer(CapacityFor(20.0));
	Adagio::TimeProcessor processor;
	processor.Init(SAMPLE_RATE, CHANNELS, &buffer, BLOCK_FRAMES);
	WriteClicks(buffer, 0, SAMPLE_RATE * 15);

	SUBCASE("down to half speed and back")
	{
		CheckClicks(processor, 1.0f, 1.5);
		CheckClicks(processor, 0.5f, 3.0);
		CheckClicks(processor, 1.0f, 2.0);
	}

	SUBCASE("up through several speeds")
	{
		for (const float speed : { 0.5f, 0.6f, 0.7f, 0.8f, 0.9f, 1.0f })
			CheckClicks(processor, speed, 2.0);
	}
}

TEST_CASE("a seek moves the reported position to its target")
{
	Adagio::RingBuffer<float> buffer(CapacityFor(20.0));
	Adagio::TimeProcessor processor;
	processor.Init(SAMPLE_RATE, CHANNELS, &buffer, BLOCK_FRAMES);
	WriteClicks(buffer, 0, SAMPLE_RATE * 5);
	CheckClicks(processor, 0.5f, 2.0);

	constexpr size_t TARGET = SAMPLE_RATE * 60 + 5000;
	buffer.Clear();
	WriteClicks(buffer, TARGET, SAMPLE_RATE * 5);
	processor.ResetStretcher(TARGET);

	std::vector<float> output(BLOCK_FRAMES * CHANNELS);
	CHECK(processor.ProcessAudio(output.data(), output.size(), false).SourceStart == (double)TARGET);
	CheckClicks(processor, 0.5f, 3.0);
	CheckClicks(processor, 1.0f, 1.5);
}
