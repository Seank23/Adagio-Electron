#pragma once
#include "OfflineProcessor.h"

#include <kfr/base/univector.hpp>

#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string_view>
#include <thread>
#include <vector>

namespace Adagio
{
	class AudioData;

	class OfflineAnalyser
	{
	public:
		OfflineAnalyser();
		~OfflineAnalyser();

		void Open(std::shared_ptr<const AudioData> source);
		void Close();

		void Add(std::unique_ptr<OfflineProcessor> processor);
		void Require(std::string_view name);

		OfflineProcessor* Find(std::string_view name) const;
		template<typename T>
		T* Find() const { return static_cast<T*>(Find(T::Name)); }

		std::shared_ptr<const kfr::univector<float>> GetSamples(int sampleRate, std::stop_token stopToken = {});

	private:
		void RunQueue(std::stop_token stopToken);

		std::shared_ptr<const AudioData> m_AudioSource;
		std::vector<std::unique_ptr<OfflineProcessor>> m_Processors;

		std::mutex m_SamplesMutex;
		std::map<int, std::shared_ptr<const kfr::univector<float>>> m_SamplesMap;

		std::mutex m_QueueMutex;
		std::condition_variable_any m_QueueChanged;
		std::deque<OfflineProcessor*> m_Queue;
		std::jthread m_Runner;
	};
}