// BeatThisNN against PyTorch, on the fixture export.py wrote, plus the chunking and the timing.
#include "../src/Analysis/Neural/BeatThisNN.h"
#include "BeatFixture.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <stdexcept>
#include <stop_token>
#include <thread>
#include <vector>

using Adagio::BeatThisNN;

namespace
{
	const BeatThisNN& Network()
	{
		static const BeatThisNN network;      // from the engine's resources, as the engine loads it
		return network;
	}
}

TEST_CASE("BeatThisNN loads the model compiled into the executable")
{
	CHECK_NOTHROW(Network());
}

TEST_CASE("BeatThisNN refuses a file that isn't its model")
{
	std::vector<unsigned char> notAModel(64, 0);
	CHECK_THROWS_AS(BeatThisNN{ notAModel }, std::runtime_error);
}

TEST_CASE("SplitTrack gives every frame to exactly one chunk")
{
	for (int numFrames : { 1, 100, 1499, 1500, 1501, 2988, 4500, 13000 })
	{
		CAPTURE(numFrames);
		std::vector<int> owners(numFrames, 0);
		for (const BeatThisNN::Chunk& chunk : BeatThisNN::SplitTrack(numFrames))
		{
			CHECK(chunk.OwnedStart >= std::max(chunk.Start, 0));
			CHECK(chunk.OwnedEnd <= chunk.Start + BeatThisNN::CHUNK_FRAMES);
			for (int frame = chunk.OwnedStart; frame < chunk.OwnedEnd; frame++)
				owners[frame]++;
		}
		CHECK(std::all_of(owners.begin(), owners.end(), [](int count) { return count == 1; }));
	}
}

TEST_CASE("BeatThisNN matches PyTorch on the fixture")
{
	const BeatFixture::Data& fixture = BeatFixture::Get();
	std::vector<float> logits((size_t)fixture.Frames * 2, -1000.0f);
	Network().Run(fixture.Spect, fixture.Frames, logits);

	float largest = 0.0f;
	int disagreements = 0;
	for (size_t i = 0; i < logits.size(); i++)
	{
		largest = std::max(largest, std::abs(logits[i] - fixture.Logits[i]));
		if ((logits[i] > 0.0f) != (fixture.Logits[i] > 0.0f))
			disagreements++;
	}
	MESSAGE("largest difference from PyTorch: " << largest << ", over " << fixture.Frames << " frames (two chunks)");
	CHECK(largest < 2e-3f);
	CHECK(disagreements == 0);
}

TEST_CASE("BeatThisNN's chunks give the same answer on separate threads")
{
	const BeatFixture::Data& fixture = BeatFixture::Get();
	std::vector<float> together((size_t)fixture.Frames * 2);
	Network().Run(fixture.Spect, fixture.Frames, together);

	std::vector<float> apart(together.size(), -1000.0f);
	std::vector<std::thread> threads;
	for (const BeatThisNN::Chunk& chunk : BeatThisNN::SplitTrack(fixture.Frames))
		threads.emplace_back([&, chunk]()
			{
				Network().RunChunk(fixture.Spect, fixture.Frames, chunk, apart);
			});
	for (std::thread& thread : threads)
		thread.join();
	CHECK(apart == together);
}

TEST_CASE("BeatThisNN runs a 30 s chunk fast enough")
{
	const int frames = BeatThisNN::CHUNK_FRAMES;
	std::vector<float> spect((size_t)frames * BeatThisNN::MEL_BANDS, 1.0f);
	std::vector<float> logits((size_t)frames * 2);
	const BeatThisNN::Chunk chunk = BeatThisNN::SplitTrack(frames)[0];
	Network().RunChunk(spect, frames, chunk, logits);      // the first run also sets up the runtime's memory

	const auto started = std::chrono::steady_clock::now();
	Network().RunChunk(spect, frames, chunk, logits);
	const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
	MESSAGE("one 30 s chunk on one thread: " << seconds << " s");
#ifdef NDEBUG
	CHECK(seconds < 2.0);       // 0.4 s on a Ryzen 7 9800X3D
#endif
}

TEST_CASE("BeatThisNN stops part-way through a chunk when asked")
{
	const int frames = BeatThisNN::CHUNK_FRAMES;
	const std::vector<float> spect((size_t)frames * BeatThisNN::MEL_BANDS, 1.0f);
	std::vector<float> logits((size_t)frames * 2);
	std::stop_source stop;
	bool finished = true;
	std::thread runner([&]() { finished = Network().RunChunk(spect, frames, BeatThisNN::SplitTrack(frames)[0], logits, stop.get_token()); });
	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	const auto asked = std::chrono::steady_clock::now();
	stop.request_stop();
	runner.join();
	const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - asked).count();
	MESSAGE("stopped " << seconds * 1000.0 << " ms after being asked");
	CHECK_FALSE(finished);
}