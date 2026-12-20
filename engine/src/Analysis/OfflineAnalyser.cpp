#include "OfflineAnalyser.h"
#include "Neural/FundamentalMap.h"
#include "AnalysisService.h"

#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace Adagio
{
	namespace
	{
		std::unique_ptr<OfflineProcessor> CreateOfflineProcessor(std::string_view name)
		{
			if (name == FundamentalMap::Name)
				return std::make_unique<FundamentalMap>();
			throw std::runtime_error("The engine has no offline processor called " + std::string(name));
		}
	}

	OfflineAnalyser::OfflineAnalyser() = default;

	OfflineAnalyser::~OfflineAnalyser()
	{
		Close();
	}

	void OfflineAnalyser::Open(std::shared_ptr<const AudioData> source)
	{
		Close();
		m_AudioSource = std::move(source);
		m_Runner = std::jthread([this](std::stop_token stopToken) { RunQueue(stopToken); });
	}

	void OfflineAnalyser::Close()
	{
		m_Runner = std::jthread();
		m_Queue.clear();
		m_Processors.clear();
		m_SamplesMap.clear();
		m_AudioSource.reset();
	}

	void OfflineAnalyser::Add(std::unique_ptr<OfflineProcessor> processor)
	{
		m_Processors.push_back(std::move(processor));

		if (!m_AudioSource)
			return;

		{
			std::lock_guard<std::mutex> lock(m_QueueMutex);
			m_Queue.push_back(m_Processors.back().get());
		}
		m_QueueChanged.notify_one();
	}

	void OfflineAnalyser::Require(std::string_view name)
	{
		if (m_AudioSource && !Find(name))
			Add(CreateOfflineProcessor(name));
	}

	OfflineProcessor* OfflineAnalyser::Find(std::string_view name) const
	{
		const auto found = std::ranges::find_if(m_Processors, [name](const auto& processor) { return processor->GetName() == name; });
		return found == m_Processors.end() ? nullptr : found->get();
	}

	std::shared_ptr<const kfr::univector<float>> OfflineAnalyser::GetSamples(int sampleRate, std::stop_token stopToken)
	{
		if (!m_AudioSource)
			return std::make_shared<const kfr::univector<float>>();

		std::lock_guard<std::mutex> lock(m_SamplesMutex);
		if (const auto found = m_SamplesMap.find(sampleRate); found != m_SamplesMap.end())
			return found->second;

		auto samples = std::make_shared<const kfr::univector<float>>(AnalysisService::Preprocess(*m_AudioSource, (float)sampleRate, stopToken));

		if (!stopToken.stop_requested())
			m_SamplesMap[sampleRate] = samples;

		return samples;
	}

	void OfflineAnalyser::RunQueue(std::stop_token stopToken)
	{
		while (true)
		{
			OfflineProcessor* processor = nullptr;
			{
				std::unique_lock<std::mutex> lock(m_QueueMutex);
				m_QueueChanged.wait(lock, stopToken, [this]() { return !m_Queue.empty(); });

				if (stopToken.stop_requested())
					return;

				processor = m_Queue.front();
				m_Queue.pop_front();
			}

			std::string error;
			try
			{
				const auto samples = GetSamples(processor->GetSampleRate(), stopToken);

				if (!stopToken.stop_requested())
					processor->Run(std::span<const float>(samples->data(), samples->size()), stopToken);
			}
			catch (const std::exception& exception)
			{
				error = exception.what();
				std::cerr << "Offline processor " << processor->GetName() << " failed: " << error << "\n" << std::flush;
			}
			processor->OnRunEnded(error);

			std::scoped_lock lock(m_QueueMutex, m_SamplesMutex);

			if (m_Queue.empty())
				m_SamplesMap.clear();
		}
	}
}