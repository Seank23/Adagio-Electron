// OfflineAnalyser with stand-in processors that record what they were given, plus one real FundamentalMap through
// Require. The analyser runs its queue on its own thread, so every wait here has a time limit: a hang fails the test
// rather than the run.
#include "../src/Analysis/OfflineAnalyser.h"
#include "../src/Analysis/OfflineProcessor.h"
#include "../src/Analysis/AnalysisService.h"
#include "../src/Analysis/Neural/FundamentalMap.h"
#include "../src/IO/AudioData.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace
{
	using Adagio::FundamentalMap;
	using Adagio::OfflineAnalyser;

	constexpr float PI = 3.14159265358979323846f;
	constexpr auto TIME_LIMIT = std::chrono::seconds(10);

	std::shared_ptr<const Adagio::AudioData> MakeStereoTone(float hz, float sampleRate, float seconds)
	{
		auto audio = std::make_shared<Adagio::AudioData>();
		audio->SampleRate = sampleRate;
		audio->Channels = 2;
		audio->SamplesPerChannel = (int)(sampleRate * seconds);
		audio->Duration = seconds;
		audio->PCMData.resize(2);
		for (auto& channel : audio->PCMData)
		{
			channel.resize(audio->SamplesPerChannel);
			for (int i = 0; i < audio->SamplesPerChannel; ++i)
				channel[i] = 0.5f * std::sin(2.0f * PI * hz * (float)i / sampleRate);
		}
		return audio;
	}

	// What the stand-in processors did, kept apart from them: Close destroys the processors.
	struct RunLog
	{
		std::mutex Mutex;
		std::condition_variable Changed;
		std::vector<std::string> Ran;              // names, in the order Run was called
		std::vector<size_t> SampleCounts;
		std::vector<const float*> SampleData;
		std::vector<std::string> Errors;           // from OnRunEnded, in order
		int Running = 0, MostRunning = 0;
		bool Started = false;
		bool SawStop = false;
		int Ended = 0;

		bool WaitForEnded(int count)
		{
			std::unique_lock<std::mutex> lock(Mutex);
			return Changed.wait_for(lock, TIME_LIMIT, [&]() { return Ended >= count; });
		}

		bool WaitForStarted()
		{
			std::unique_lock<std::mutex> lock(Mutex);
			return Changed.wait_for(lock, TIME_LIMIT, [&]() { return Started; });
		}
	};

	enum class Behaviour { Finish, Throw, WaitForStop };

	class FakeProcessor : public Adagio::OfflineProcessor
	{
	public:
		static constexpr std::string_view Name = "Fake";

		FakeProcessor(std::shared_ptr<RunLog> log, std::string name = std::string(Name), int sampleRate = 8000, Behaviour behaviour = Behaviour::Finish)
			: m_Log(std::move(log)), m_Name(std::move(name)), m_SampleRate(sampleRate), m_Behaviour(behaviour)
		{
		}

		virtual std::string_view GetName() const override { return m_Name; }
		virtual int GetSampleRate() const override { return m_SampleRate; }

		virtual void Run(std::span<const float> samples, std::stop_token stopToken) override
		{
			{
				std::lock_guard<std::mutex> lock(m_Log->Mutex);
				m_Log->Ran.push_back(m_Name);
				m_Log->SampleCounts.push_back(samples.size());
				m_Log->SampleData.push_back(samples.data());
				m_Log->MostRunning = std::max(m_Log->MostRunning, ++m_Log->Running);
				m_Log->Started = true;
			}
			m_Log->Changed.notify_all();

			if (m_Behaviour == Behaviour::Finish)
				std::this_thread::sleep_for(std::chrono::milliseconds(20));    // long enough for another to overlap, if one could

			if (m_Behaviour == Behaviour::WaitForStop)
			{
				std::mutex mutex;
				std::condition_variable_any wake;
				std::unique_lock<std::mutex> lock(mutex);
				wake.wait(lock, stopToken, []() { return false; });
			}

			std::lock_guard<std::mutex> lock(m_Log->Mutex);
			m_Log->Running--;
			m_Log->SawStop = stopToken.stop_requested();

			if (m_Behaviour == Behaviour::Throw)
				throw std::runtime_error("no notes here");
		}

		virtual void OnRunEnded(const std::string& error) override
		{
			{
				std::lock_guard<std::mutex> lock(m_Log->Mutex);
				m_Log->Errors.push_back(error);
				m_Log->Ended++;
			}
			m_Log->Changed.notify_all();
		}

	private:
		std::shared_ptr<RunLog> m_Log;
		std::string m_Name;
		int m_SampleRate;
		Behaviour m_Behaviour;
	};

	template<typename Condition>
	bool Eventually(const Condition& condition)
	{
		const auto deadline = std::chrono::steady_clock::now() + TIME_LIMIT;
		while (!condition())
		{
			if (std::chrono::steady_clock::now() > deadline)
				return false;
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		return true;
	}
}

TEST_CASE("an offline analyser with no track keeps what is added but runs nothing")
{
	auto log = std::make_shared<RunLog>();
	OfflineAnalyser offlineAnalyser;
	CHECK(offlineAnalyser.Find(FakeProcessor::Name) == nullptr);

	offlineAnalyser.Add(std::make_unique<FakeProcessor>(log));
	Adagio::OfflineProcessor* found =offlineAnalyser.Find(FakeProcessor::Name);
	REQUIRE(found != nullptr);
	CHECK(found->GetName() == FakeProcessor::Name);
	CHECK(offlineAnalyser.Find<FakeProcessor>() == found);
	CHECK(offlineAnalyser.Find("Other") == nullptr);

	// Require builds nothing without a track to run it on.
	offlineAnalyser.Require(FundamentalMap::Name);
	CHECK(offlineAnalyser.Find<FundamentalMap>() == nullptr);

	std::this_thread::sleep_for(std::chrono::milliseconds(50));
	std::lock_guard<std::mutex> lock(log->Mutex);
	CHECK(log->Ran.empty());
	CHECK(log->Ended == 0);
}

TEST_CASE("an offline analyser runs a processor on the track at the processor's own sample rate")
{
	auto log = std::make_shared<RunLog>();
	OfflineAnalyser offlineAnalyser;
	offlineAnalyser.Open(MakeStereoTone(440.0f, 44100.0f, 1.0f));

	offlineAnalyser.Add(std::make_unique<FakeProcessor>(log, "At8k", 8000));
	REQUIRE(log->WaitForEnded(1));
	offlineAnalyser.Add(std::make_unique<FakeProcessor>(log, "At4k", 4000));
	REQUIRE(log->WaitForEnded(2));

	std::lock_guard<std::mutex> lock(log->Mutex);
	CHECK(std::abs((int)log->SampleCounts[0] - 8000) <= 1);
	CHECK(std::abs((int)log->SampleCounts[1] - 4000) <= 1);
	CHECK(log->Errors == std::vector<std::string>{ "", "" });
	CHECK_FALSE(log->SawStop);
}

TEST_CASE("an offline analyser runs its processors one at a time, in the order they were added")
{
	auto log = std::make_shared<RunLog>();
	OfflineAnalyser offlineAnalyser;
	offlineAnalyser.Open(MakeStereoTone(440.0f, 44100.0f, 1.0f));

	for (const char* name : { "First", "Second", "Third" })
		offlineAnalyser.Add(std::make_unique<FakeProcessor>(log, name));
	REQUIRE(log->WaitForEnded(3));

	std::lock_guard<std::mutex> lock(log->Mutex);
	CHECK(log->Ran == std::vector<std::string>{ "First", "Second", "Third" });
	CHECK(log->MostRunning == 1);
	CHECK(offlineAnalyser.Find("Second") != nullptr);
}

TEST_CASE("an offline analyser tells a processor that failed why, and goes on to the next")
{
	auto log = std::make_shared<RunLog>();
	OfflineAnalyser offlineAnalyser;
	offlineAnalyser.Open(MakeStereoTone(440.0f, 44100.0f, 1.0f));

	offlineAnalyser.Add(std::make_unique<FakeProcessor>(log, "Fails", 8000, Behaviour::Throw));
	offlineAnalyser.Add(std::make_unique<FakeProcessor>(log, "Finishes"));
	REQUIRE(log->WaitForEnded(2));

	std::lock_guard<std::mutex> lock(log->Mutex);
	CHECK(log->Ran == std::vector<std::string>{ "Fails", "Finishes" });
	CHECK(log->Errors == std::vector<std::string>{ "no notes here", "" });
}

TEST_CASE("an offline analyser stops a running processor when it closes, and still ends its run")
{
	auto log = std::make_shared<RunLog>();

	SUBCASE("by Close")
	{
		OfflineAnalyser offlineAnalyser;
		offlineAnalyser.Open(MakeStereoTone(440.0f, 44100.0f, 1.0f));
		offlineAnalyser.Add(std::make_unique<FakeProcessor>(log, std::string(FakeProcessor::Name), 8000, Behaviour::WaitForStop));
		REQUIRE(log->WaitForStarted());

		offlineAnalyser.Close();
		CHECK(offlineAnalyser.Find(FakeProcessor::Name) == nullptr);
	}

	SUBCASE("by its destructor")
	{
		OfflineAnalyser offlineAnalyser;
		offlineAnalyser.Open(MakeStereoTone(440.0f, 44100.0f, 1.0f));
		offlineAnalyser.Add(std::make_unique<FakeProcessor>(log, std::string(FakeProcessor::Name), 8000, Behaviour::WaitForStop));
		REQUIRE(log->WaitForStarted());
	}

	// A processor waited on (FundamentalMap::WaitFor) relies on OnRunEnded to let its waiters go.
	std::lock_guard<std::mutex> lock(log->Mutex);
	CHECK(log->SawStop);
	CHECK(log->Ended == 1);
}

TEST_CASE("opening another track drops the last track's processors")
{
	auto log = std::make_shared<RunLog>();
	OfflineAnalyser offlineAnalyser;
	offlineAnalyser.Open(MakeStereoTone(440.0f, 44100.0f, 1.0f));
	offlineAnalyser.Add(std::make_unique<FakeProcessor>(log));
	REQUIRE(log->WaitForEnded(1));

	offlineAnalyser.Open(MakeStereoTone(220.0f, 44100.0f, 0.5f));
	CHECK(offlineAnalyser.Find(FakeProcessor::Name) == nullptr);

	// And runs the next on the new track.
	offlineAnalyser.Add(std::make_unique<FakeProcessor>(log));
	REQUIRE(log->WaitForEnded(2));
	std::lock_guard<std::mutex> lock(log->Mutex);
	CHECK(std::abs((int)log->SampleCounts[1] - 4000) <= 1);
}

TEST_CASE("an offline analyser gives the track preprocessed at each sample rate")
{
	const auto source = MakeStereoTone(440.0f, 44100.0f, 1.0f);
	OfflineAnalyser offlineAnalyser;
	offlineAnalyser.Open(source);

	for (int sampleRate : { 4000, 8000, 16000 })
	{
		CAPTURE(sampleRate);
		const auto samples = offlineAnalyser.GetSamples(sampleRate);
		REQUIRE(samples != nullptr);
		const kfr::univector<float> expected = Adagio::AnalysisService::Preprocess(*source, (float)sampleRate);
		REQUIRE(samples->size() == expected.size());
		CHECK(std::ranges::equal(*samples, expected));
	}

	// Asked again while kept, the same copy.
	CHECK(offlineAnalyser.GetSamples(8000) == offlineAnalyser.GetSamples(8000));
}

TEST_CASE("an offline analyser shares one copy of the samples with its processors, and lets it go once they have run")
{
	auto log = std::make_shared<RunLog>();
	OfflineAnalyser offlineAnalyser;
	offlineAnalyser.Open(MakeStereoTone(440.0f, 44100.0f, 1.0f));

	auto samples = offlineAnalyser.GetSamples(8000);
	const std::weak_ptr<const kfr::univector<float>> kept = samples;

	offlineAnalyser.Add(std::make_unique<FakeProcessor>(log, "First"));
	offlineAnalyser.Add(std::make_unique<FakeProcessor>(log, "Second"));
	REQUIRE(log->WaitForEnded(2));
	{
		std::lock_guard<std::mutex> lock(log->Mutex);
		CHECK(log->SampleData[0] == samples->data());
		CHECK(log->SampleData[1] == samples->data());
	}

	samples.reset();
	CHECK(Eventually([&]() { return kept.expired(); }));
}

TEST_CASE("an offline analyser requires a processor once, by name")
{
	OfflineAnalyser offlineAnalyser;
	offlineAnalyser.Open(MakeStereoTone(220.0f, 44100.0f, 2.0f));

	offlineAnalyser.Require(FundamentalMap::Name);
	FundamentalMap* map = offlineAnalyser.Find<FundamentalMap>();
	REQUIRE(map != nullptr);

	offlineAnalyser.Require(FundamentalMap::Name);
	CHECK(offlineAnalyser.Find<FundamentalMap>() == map);

	// Built in the background; an on-demand frame waits for its part of the map.
	map->WaitFor(1.0);
	CHECK(map->Covers(1.0));

	CHECK_THROWS_AS(offlineAnalyser.Require("NoSuchProcessor"), std::runtime_error);
	CHECK(offlineAnalyser.Find("NoSuchProcessor") == nullptr);
}

TEST_CASE("an offline analyser gives no samples with no track, and keeps none from a stopped preprocess")
{
	OfflineAnalyser offlineAnalyser;
	const auto none = offlineAnalyser.GetSamples(8000);
	REQUIRE(none != nullptr);
	CHECK(none->empty());

	offlineAnalyser.Open(MakeStereoTone(440.0f, 44100.0f, 1.0f));
	std::stop_source stopSource;
	stopSource.request_stop();
	const auto stopped = offlineAnalyser.GetSamples(8000, stopSource.get_token());
	REQUIRE(stopped != nullptr);
	CHECK(stopped->empty());

	// Asked again, unstopped, the whole track.
	const auto whole = offlineAnalyser.GetSamples(8000);
	CHECK(whole != stopped);
	CHECK(std::abs((int)whole->size() - 8000) <= 1);
}

TEST_CASE("Parallelise does every item once, and passes a worker's failure on")
{
	constexpr int ITEM_COUNT = 200;
	std::vector<std::atomic<int>> done(ITEM_COUNT);
	Adagio::Parallelise(ITEM_COUNT, {}, [&](int, int item) { done[item]++; });
	CHECK(std::ranges::all_of(done, [](const std::atomic<int>& count) { return count == 1; }));

	// The failing item is the last, so the other workers are still running when it throws.
	for (int attempt = 0; attempt < 20; attempt++)
	{
		CHECK_THROWS_WITH_AS(Adagio::Parallelise(ITEM_COUNT, {}, [](int, int item)
			{
				std::this_thread::sleep_for(std::chrono::microseconds(50));
				if (item == ITEM_COUNT - 1)
					throw std::runtime_error("worker failed");
			}), "worker failed", std::runtime_error);
	}
}
