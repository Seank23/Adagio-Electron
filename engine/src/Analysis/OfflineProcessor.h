#pragma once

#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <thread>
#include <vector>

namespace Adagio
{
	class OfflineProcessor
	{
	public:
		virtual ~OfflineProcessor() = default;

		virtual std::string_view GetName() const = 0;
		virtual int GetSampleRate() const = 0;

		virtual void Run(std::span<const float> samples, std::stop_token stopToken) = 0;
		virtual void OnRunEnded(const std::string& error) {}

		virtual void WaitFor(double seconds) const {}
	};

	inline int WorkerCount()
	{
		return std::clamp((int)std::thread::hardware_concurrency() / 2, 1, 4);
	}

	template<typename Work>
	void Parallelise(int itemCount, std::stop_token stopToken, const Work& work)
	{
		std::atomic<int> nextItem{ 0 };
		std::atomic<bool> failed{ false };
		std::exception_ptr failure;
		std::mutex failureMutex;

		std::vector<std::jthread> workers;
		int workerCount = WorkerCount();
		for (int worker = 0; worker < std::min(workerCount, itemCount); worker++)
		{
			workers.emplace_back([&, worker]()
				{
					try
					{
						for (int item = nextItem++; item < itemCount && !failed && !stopToken.stop_requested(); item = nextItem++)
							work(worker, item);
					}
					catch (...)
					{
						std::lock_guard<std::mutex> lock(failureMutex);
						if (!failure)
							failure = std::current_exception();
						failed = true;
					}
				});
		}

		for (std::jthread& worker : workers)
			worker.join();

		if (failure)
			std::rethrow_exception(failure);
	}
}