#include "AnalysisService.h"
#include "AnalysisPipeline.h"
#include "AnalysisStage.h"
#include "PipelineStore.h"
#include "SpectrumSmoother.h"
#include "../Core/PcmFeeder.h"
#include "../Core/BinaryFrame.h"
#include "../Core/HighResolutionTimer.h"
#include "../Core/MessageQueue.h"
#include "../IO/AudioData.h"
#include "../IO/PlaybackService.h"
#include "OfflineAnalyser.h"

#include <kfr/dsp.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace Adagio
{
	AnalysisService::AnalysisService(std::unique_ptr<AnalysisPipeline> pipeline)
		: m_Pipeline(std::move(pipeline))
	{
	}

	AnalysisService::~AnalysisService()
	{
	}

	void AnalysisService::Init(std::shared_ptr<PcmFeeder> feeder, AnalysisParams params, const PlaybackService* playback, OfflineAnalyser* offlineAnalyser)
	{
		StopAnalysis();
		ClearTrackers();
		m_Pipeline->ResetPerTrackSettings();

		m_Feeder = feeder;
		m_Playback = playback;
		m_Params = params;
		m_AudioSource = m_Feeder->GetAudioSource();
		m_OfflineAnalyser = offlineAnalyser;

		LoadAnalysisBuffer();
		RequireOfflineAnalysis();
	}

	void AnalysisService::SetParams(const AnalysisParams& params)
	{
		// The thread reads m_Params and the buffer on every pass, and its spectrum average holds vectors of the old bin
		// count, so it never sees a change: it stops, and a new one starts clean. PersistentData is kept.
		const bool wasRunning = m_Running.load(std::memory_order_acquire);
		StopAnalysis();

		const bool rateChanged = params.SampleRate != m_Params.SampleRate;
		m_Params = params;
		if (rateChanged && m_AudioSource)
			LoadAnalysisBuffer();

		if (wasRunning)
			StartAnalysis();
	}

	void AnalysisService::LoadAnalysisBuffer()
	{
		auto samples = m_OfflineAnalyser->GetSamples((int)m_Params.SampleRate);
		m_AnalysisBuffer = std::make_unique<RingBuffer<float>>(samples->size());
		m_AnalysisBuffer->Write(samples->data(), samples->size());
	}

	void AnalysisService::RequireOfflineAnalysis()
	{
		if (!m_OfflineAnalyser)
			return;

		for (auto name : m_Pipeline->RequiredOfflineAnalysis())
			m_OfflineAnalyser->Require(name);
	}

	std::unique_ptr<AnalysisPipeline> AnalysisService::BuildPipeline(const PipelineDefinition& definition, std::vector<std::string>& outWarnings)
	{
		std::unique_ptr<AnalysisPipeline> pipeline = std::make_unique<AnalysisPipeline>();
		for (const StageEntry& entry : definition.Stages)
		{
			std::unique_ptr<AnalysisStage> stage = CreateStage(entry.StageID);
			if (!stage)
			{
				outWarnings.push_back("Ignoring " + definition.ID + " / " + entry.StageID + ": the engine has no such stage.");
				continue;
			}
			pipeline->AddStage(std::move(stage));

			for (const auto& [key, value] : entry.Defaults.items())
			{
				std::string error;
				if (!pipeline->SetDefault(entry.StageID, key, value, error))
					outWarnings.push_back("Ignoring default " + definition.ID + " / " + entry.StageID + " / " + key + ": " + error);
			}
			for (const auto& [key, value] : entry.Settings.items())
			{
				std::string error;
				if (!pipeline->SetSetting(entry.StageID, key, value, error))
					outWarnings.push_back("Ignoring " + definition.ID + " / " + entry.StageID + " / " + key + ": " + error);
			}
		}
		return pipeline;
	}

	void AnalysisService::SwitchPipeline(std::unique_ptr<AnalysisPipeline> pipeline)
	{
		const bool wasRunning = m_Running.load(std::memory_order_acquire);
		StopAnalysis();

		const nlohmann::json trackValues = m_Pipeline->GetPerTrackValuesJson();
		m_Pipeline = std::move(pipeline);
		for (const auto& [stage, settings] : trackValues.items())
		{
			for (const auto& [key, value] : settings.items())
			{
				std::string error;
				m_Pipeline->SetSetting(stage, key, value, error);
			}
		}

		ClearTrackers();
		RequireOfflineAnalysis();
		if (wasRunning)
			StartAnalysis();
	}

	void AnalysisService::RestoreDefaults()
	{
		m_Pipeline->ResetAllSettings();
	}

	nlohmann::json AnalysisService::GetSchemaJson() const
	{
		return m_Pipeline->GetSchemaJson();
	}

	nlohmann::json AnalysisService::GetPipelineValues() const
	{
		return m_Pipeline->GetValuesJson();
	}

	bool AnalysisService::SetSetting(const std::string& stage, const std::string& key, const nlohmann::json& value, std::string& outError)
	{
		return m_Pipeline->SetSetting(stage, key, value, outError);
	}

	void AnalysisService::Reset()
	{
		StopAnalysis();
		m_OfflineAnalyser = nullptr;
		m_Feeder.reset();
		m_Playback = nullptr;
		m_Params = AnalysisParams{};
		m_AudioSource.reset();
		ClearTrackers();
		m_AnalysisBuffer.reset();
	}

	void AnalysisService::ClearTrackers()
	{
		m_Pipeline->ResetPersistentData();
		MessageQueue::GetInstance().Push(nlohmann::json{ {"type", Protocol::Event::AnalysisReset} }.dump());
	}

	void AnalysisService::StartAnalysis()
	{
		// Prevent a second StartAnalysis from starting a second thread.
		if (m_Running.exchange(true, std::memory_order_acq_rel))
			return;
		if (!m_Pipeline || !m_AnalysisBuffer)
		{
			m_Running.store(false, std::memory_order_release);
			return;
		}

		m_AnalysisThread = std::thread([this]()
		{
			SpectrumSmoother smoother;
			auto lastAnalysisEvent = std::chrono::steady_clock::now() - AnalysisEventInterval;
			HighResolutionTimer timer;
			bool anchored = false;
			while (m_Running)
			{
				if (m_ResetRequested.exchange(false))
				{
					m_Pipeline->ResetPersistentData();
					smoother.Reset();
					MessageQueue::GetInstance().Push(nlohmann::json{ {"type", Protocol::Event::AnalysisReset} }.dump());
				}

				const double playhead = EstimatePlayhead();
				const double analysisStreamPos = playhead * m_Params.SampleRate;

				const bool seeked = SyncSeekGeneration();
				if (seeked || !anchored || analysisStreamPos < m_LastAnalysisStreamPos)
				{
					if (seeked)
						smoother.Reset();
					m_LastAnalysisStreamPos = analysisStreamPos;
					anchored = true;
					continue;
				}

				const double hopSamples = m_Params.HopSize * m_Playback->GetSpeed();
				const double deltaSamples = analysisStreamPos - m_LastAnalysisStreamPos;
				if (deltaSamples >= hopSamples)
				{
					// Advance by exactly one hop, so the time it takes to wake and process doesn't stretch every period. Only a stall of
					// two hops or more resyncs to the playhead instead of bursting frames to catch up.
					const bool stalled = deltaSamples >= 2.0 * hopSamples;
					const double advanceSamples = stalled ? deltaSamples : hopSamples;
					const double deltaTime = std::min(advanceSamples / m_Params.SampleRate, MaxDeltaSeconds);
					std::unique_ptr<AnalysisResult> result = ProcessFrameAt(playhead, deltaTime);
					AnalysisContext& context = *result->Context;
					const double frameSeconds = m_Params.HopSize / (double)m_Params.SampleRate;
					smoother.Apply(context.Magnitudes, context.BinSmoothingSeconds, m_Params.FrameSmoothing, frameSeconds, deltaTime / m_Playback->GetSpeed());
					PublishSpectrum(*result);

					// The interval is added rather than reset to now, so frames that land just past it don't stretch every
					// period. Frames further apart than two intervals send one each.
					const auto now = std::chrono::steady_clock::now();
					const auto sinceEvent = now - lastAnalysisEvent;
					if (sinceEvent >= AnalysisEventInterval)
					{
						MessageQueue::GetInstance().Push(AnalysisPipeline::GetResultJson(*result).dump());
						lastAnalysisEvent = sinceEvent >= 2 * AnalysisEventInterval ? now : lastAnalysisEvent + AnalysisEventInterval;
					}
					m_LastAnalysisStreamPos = stalled ? analysisStreamPos : m_LastAnalysisStreamPos + hopSamples;
				}
				else
				{
					timer.SleepFor(std::chrono::milliseconds(1));
				}
			}
		});
	}

	void AnalysisService::StopAnalysis()
	{
		m_Running.store(false, std::memory_order_release);
		if (m_AnalysisThread.joinable())
			m_AnalysisThread.join();
	}

	void AnalysisService::RequestCurrentFrameAnalysis()
	{
		// Ensure that the analysis thread is not running before making an adhoc request
		if (m_Running.load(std::memory_order_acquire) || !m_Pipeline || !m_AnalysisBuffer)
			return;

		SyncSeekGeneration();
		PublishCurrentFrame();
	}

	void AnalysisService::ResetAnalysis()
	{
		if (m_Running.load(std::memory_order_acquire))
		{
			m_ResetRequested.store(true, std::memory_order_release);
		}
		else
		{
			ClearTrackers();
		}
	}

	void AnalysisService::PublishCurrentFrame()
	{
		const double playhead = EstimatePlayhead();

		for (auto name : m_Pipeline->RequiredOfflineAnalysis())
			m_OfflineAnalyser->Find(name)->WaitFor(playhead);

		// An on-demand frame covers no playback, but weighting it by zero would leave the key blank after a paused seek.
		std::unique_ptr<AnalysisResult> result = ProcessFrameAt(EstimatePlayhead(), m_Params.HopSize / (double)m_Params.SampleRate);
		PublishSpectrum(*result);
		MessageQueue::GetInstance().Push(AnalysisPipeline::GetResultJson(*result).dump());
	}

	void AnalysisService::PublishSpectrum(const AnalysisResult& result)
	{
		const AnalysisContext& context = *result.Context;
		const std::span<const float> magnitudes(context.Magnitudes.data(), context.Magnitudes.size());
		const FrequencyAxis& axis = *context.FreqAxis;
		MessageQueue::GetInstance().PushBinary(axis.IsLog()
			? BinaryFrame::EncodeLogSpectrum(magnitudes, axis.BinsPerOctave(), axis.MinFreq(), result.Timestamp, m_SeekGenerationSeen)
			: BinaryFrame::EncodeSpectrum(magnitudes, axis.BinFreq(), result.Timestamp, m_SeekGenerationSeen));
	}

	bool AnalysisService::SyncSeekGeneration()
	{
		const uint32_t generation = m_Feeder->GetSeekGeneration();
		if (generation == m_SeekGenerationSeen)
			return false;

		// A seek keeps the trackers: only resetAnalysis clears them. The key decays by source time and the
		// chord window drops frames by their distance from the playhead, so both settle after a jump.
		m_SeekGenerationSeen = generation;
		return true;
	}

	double AnalysisService::ExtrapolatePlayhead(double playbackTime, double lastFrameTimestamp, double now, double speed, bool playing)
	{
		if (!playing || lastFrameTimestamp <= 0.0)
			return playbackTime;

		const double wallDelta = std::clamp(now - lastFrameTimestamp, 0.0, MaxDeltaSeconds);
		return playbackTime + wallDelta * speed;
	}

	double AnalysisService::EstimatePlayhead() const
	{
		const double now = std::chrono::high_resolution_clock::now().time_since_epoch().count() / 1e9;
		const double speed = m_Playback ? m_Playback->GetSpeed() : 1.0;
		return ExtrapolatePlayhead(m_Feeder->GetPlaybackTime(), m_Feeder->GetLastPlaybackFrameTimestamp(), now, speed, m_Running.load(std::memory_order_acquire));
	}

	std::unique_ptr<AnalysisResult> AnalysisService::ProcessFrameAt(double sourceSeconds, double deltaTime)
	{
		int currentFrameStart = std::clamp(static_cast<int>(sourceSeconds * m_Params.SampleRate - m_Params.FrameLength / (float)2), 0, (int)m_AnalysisBuffer->GetCapacity());
		kfr::univector<float> samples(m_Params.FrameLength);
		size_t samplesRead = m_AnalysisBuffer->Read(samples.data(), m_Params.FrameLength, currentFrameStart);

		AudioFrame frame;
		frame.SampleRate = static_cast<uint32_t>(m_Params.SampleRate);
		frame.FrameLength = static_cast<uint32_t>(m_Params.FrameLength);
		frame.Timestamp = sourceSeconds;
		frame.DeltaTime = deltaTime;
		frame.Samples = samples;
		frame.OfflineAnalyser = m_OfflineAnalyser;
		return m_Pipeline->ProcessFrame(frame);
	}

	kfr::univector<float> AnalysisService::Preprocess(const AudioData& source, float sampleRate, std::stop_token stopToken)
	{
		const auto& sourcePcm = source.PCMData;
		const size_t sourceSamples = source.SamplesPerChannel;
		const int channels = source.Channels;

		// Mix down to mono. If multichannel, average channels.
		kfr::univector<float> mono(sourceSamples);
		if (channels <= 1)
		{
			if (sourceSamples > 0)
				std::copy(sourcePcm[0].begin(), sourcePcm[0].begin() + sourceSamples, mono.begin());
		}
		else
		{
			for (size_t i = 0; i < sourceSamples; ++i)
			{
				float sum = 0.0f;
				for (int c = 0; c < channels; ++c)
					sum += sourcePcm[c][i];
				mono[i] = sum / (float)channels;
			}
		}
		if (sampleRate == source.SampleRate)
			return mono;

		// The anti-alias filter only when downsampling: upsampling would put its cutoff above the source's own Nyquist.
		if (sampleRate < source.SampleRate)
		{
			const kfr::iir_params<double> designed = kfr::to_sos<double>(kfr::iir_lowpass(kfr::butterworth<double>(12), sampleRate / 2.0, (double)source.SampleRate));
			kfr::iir_params<float> filterParams;
			for (const kfr::biquad_section<double>& section : designed)
				filterParams.push_back(kfr::biquad_section<float>(section));
			mono = kfr::iir(mono, filterParams);
		}

		kfr::samplerate_converter<float> resampler = kfr::resampler<float>(kfr::resample_quality::high, (size_t)sampleRate, (size_t)source.SampleRate);
		const size_t outputSamples = (size_t)resampler.output_size_for_input(sourceSamples);

		const size_t delay = (size_t)std::lround(resampler.get_fractional_delay());
		mono.resize(sourceSamples + (size_t)std::ceil((delay + 1) * source.SampleRate / sampleRate), 0.0f);
		kfr::univector<float> delayed(resampler.output_size_for_input(mono.size()));

		constexpr size_t BLOCK_SIZE = 65536;
		for (size_t written = 0, read = 0; written < delayed.size();)
		{
			if (stopToken.stop_requested())
				return {};

			const size_t countThisBlock = std::min(BLOCK_SIZE, delayed.size() - written);
			const size_t needed = (size_t)resampler.input_size_for_output(countThisBlock);
			kfr::univector<float, 0> block = delayed.slice(written, countThisBlock);
			resampler.process(block, mono.slice(read, needed));
			written += countThisBlock;
			read += needed;
		}

		return kfr::univector<float>(delayed.begin() + delay, delayed.begin() + delay + outputSamples);
	}

	nlohmann::json AnalysisService::ParamsJson(const AnalysisParams& params)
	{
		return {
			{"sampleRate", (int)params.SampleRate},
			{"frameLength", params.FrameLength},
			{"hopSize", params.HopSize},
			{"frameSmoothing", params.FrameSmoothing},
		};
	}
}
