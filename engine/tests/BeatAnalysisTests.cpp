// BeatAnalysis end to end on a click track, run by OfflineAnalyser as the engine runs it: the event, hints and stopping.
// The network is the real one.
#include "../src/Analysis/Rhythm/BeatAnalysis.h"
#include "../src/Analysis/OfflineAnalyser.h"
#include "../src/IO/AudioData.h"

#include <doctest/doctest.h>

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <vector>

using Adagio::AudioData;
using Adagio::BeatAnalysis;
using Adagio::OfflineAnalyser;

namespace
{
	// Mono clicks at 44.1 kHz, every beat at `bpm`, the first of every four louder and lower.
	std::shared_ptr<AudioData> ClickTrack(double bpm, double seconds)
	{
		auto audio = std::make_shared<AudioData>();
		audio->SampleRate = 44100.0f;
		audio->Channels = 1;
		audio->SamplesPerChannel = (int)(seconds * audio->SampleRate);
		audio->Duration = (float)seconds;
		audio->PCMData.resize(1);
		audio->PCMData[0].resize(audio->SamplesPerChannel, 0.0f);
		int index = 0;
		for (double time = 0.25; time < seconds - 0.1; time += 60.0 / bpm, index++)
		{
			const bool downbeat = index % 4 == 0;
			const double hz = downbeat ? 1000.0 : 1600.0;
			const size_t start = (size_t)(time * audio->SampleRate);
			for (int n = 0; n < 2000 && start + n < audio->PCMData[0].size(); n++)
				audio->PCMData[0][start + n] = (float)((downbeat ? 0.8 : 0.5) * std::sin(2.0 * 3.14159265358979 * hz * n / 44100.0) * std::exp(-n / 400.0));
		}
		return audio;
	}

	// Collects what the listener is given, from whichever thread gives it.
	struct Updates
	{
		std::mutex Mutex;
		std::condition_variable Changed;
		std::vector<nlohmann::json> Received;

		BeatAnalysis::Listener Listener()
		{
			return [this](const nlohmann::json& json)
				{
					std::lock_guard lock(Mutex);
					Received.push_back(json);
					Changed.notify_all();
				};
		}

		nlohmann::json WaitFor(size_t count)
		{
			std::unique_lock lock(Mutex);
			REQUIRE(Changed.wait_for(lock, std::chrono::seconds(120), [&]() { return Received.size() >= count; }));
			return Received[count - 1];
		}
	};

	// Opens the track and starts on its beats.
	BeatAnalysis& Start(OfflineAnalyser& analyser, std::shared_ptr<AudioData> audio, const std::string& path, Updates& updates)
	{
		analyser.Open(audio);
		analyser.Add(std::make_unique<BeatAnalysis>(path, updates.Listener()));
		return *analyser.Find<BeatAnalysis>();
	}
}

TEST_CASE("BeatAnalysis finds the beats of a click track in the background")
{
	Updates updates;
	const std::shared_ptr<AudioData> clicks = ClickTrack(120.0, 40.0);
	OfflineAnalyser analyser;
	const auto started = std::chrono::steady_clock::now();
	const BeatAnalysis& beats = Start(analyser, clicks, "clicks.wav", updates);
	CHECK(std::chrono::steady_clock::now() - started < std::chrono::milliseconds(50));
	CHECK(beats.ToJson()["state"] == "building");

	const nlohmann::json json = updates.WaitFor(1);
	REQUIRE(json["state"] == "ready");
	CHECK(json["path"] == "clicks.wav");
	CHECK(json["tempo"].get<double>() == doctest::Approx(120.0).epsilon(0.02));
	const std::vector<double> times = json["times"];
	const std::vector<int> numbers = json["beatNumbers"];
	REQUIRE(times.size() == numbers.size());
	CHECK(times.size() >= 70);
	CHECK(std::is_sorted(times.begin(), times.end()));
	// In seconds: the clicks are half a second apart, up to the end of the track.
	CHECK(times.back() <= 40.0);
	CHECK((times.back() - times.front()) / (times.size() - 1) == doctest::Approx(0.5).epsilon(0.02));
	const int beatsPerBar = json["beatsPerBar"];
	CHECK(std::all_of(numbers.begin(), numbers.end(), [&](int n) { return n >= 1 && n <= beatsPerBar; }));
}

TEST_CASE("BeatAnalysis retracks at once for a hint, and refuses a bad one")
{
	Updates updates;
	OfflineAnalyser analyser;
	BeatAnalysis& beats = Start(analyser, ClickTrack(120.0, 40.0), "clicks.wav", updates);
	updates.WaitFor(1);

	std::string error;
	BeatAnalysis::Hints hints;
	hints.BeatsPerBar = 3;
	REQUIRE(beats.SetHints(hints, error));
	// SetHints retracks on the caller's thread, so the update is already in.
	const nlohmann::json json = updates.WaitFor(2);
	CHECK(json["beatsPerBar"] == 3);
	CHECK(json["hints"]["beatsPerBar"] == 3);

	hints.BeatsPerBar = 9;
	CHECK_FALSE(beats.SetHints(hints, error));
	CHECK(!error.empty());
	hints = {};
	hints.MinBpm = 100.0;
	hints.MaxBpm = 110.0;
	CHECK_FALSE(beats.SetHints(hints, error));
	CHECK(beats.ToJson()["beatsPerBar"] == 3);       // a refused hint changes nothing
}

TEST_CASE("BeatAnalysis stops quickly when the track closes part-way, and says nothing")
{
	Updates updates;
	OfflineAnalyser analyser;
	Start(analyser, ClickTrack(120.0, 300.0), "long.wav", updates);
	std::this_thread::sleep_for(std::chrono::milliseconds(1200));
	const auto asked = std::chrono::steady_clock::now();
	analyser.Close();
	const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - asked).count();
	MESSAGE("closed in " << seconds * 1000.0 << " ms");
	CHECK(seconds < 1.0);
	CHECK(updates.Received.empty());
}