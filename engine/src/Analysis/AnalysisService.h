#pragma once
#include "../Core/EngineParams.h"

#include <kfr/base/univector.hpp>

#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include <stop_token>

namespace Adagio
{
	struct AnalysisResult;
	struct PipelineDefinition;

	class PcmFeeder;
	class AnalysisPipeline;
	class AudioData;
	class PlaybackService;
	class OfflineAnalyser;

	template<typename T>
	class RingBuffer;

	class AnalysisService
	{
	public:
		explicit AnalysisService(std::unique_ptr<AnalysisPipeline> pipeline);
		~AnalysisService();

		void Init(std::shared_ptr<PcmFeeder> feeder, AnalysisParams params, const PlaybackService* playback, OfflineAnalyser* offlineAnalyser);
		void SetParams(const AnalysisParams& params);
		void Reset();
		void StartAnalysis();
		void StopAnalysis();
		void RequestCurrentFrameAnalysis();
		void ResetAnalysis();

		void SwitchPipeline(std::unique_ptr<AnalysisPipeline> pipeline);
		void RestoreDefaults();

		nlohmann::json GetSchemaJson() const;
		nlohmann::json GetPipelineValues() const;
		bool SetSetting(const std::string& stage, const std::string& key, const nlohmann::json& value, std::string& outError);

		const AnalysisParams& GetParams() const { return m_Params; }

		static double ExtrapolatePlayhead(double playbackTime, double lastFrameTimestamp, double now, double speed, bool playing);
		static std::unique_ptr<AnalysisPipeline> BuildPipeline(const PipelineDefinition& definition, std::vector<std::string>& outWarnings);
		static kfr::univector<float> Preprocess(const AudioData& source, float sampleRate, std::stop_token stopToken = {});

		static nlohmann::json ParamsJson(const AnalysisParams& params);

	private:
		// A stall longer than this is a hiccup, not audio heard; it shouldn't outweigh the history.
		static constexpr double MaxDeltaSeconds = 0.25;
		// Frames arrive at sampleRate / hopSize a second, so the analysis event goes by wall time: 31.25 Hz at any setting.
		static constexpr std::chrono::microseconds AnalysisEventInterval{ 32000 };

		void ClearTrackers();
		void LoadAnalysisBuffer();
		void RequireOfflineAnalysis();
		double EstimatePlayhead() const;
		std::unique_ptr<AnalysisResult> ProcessFrameAt(double sourceSeconds, double deltaTime);
		void PublishCurrentFrame();
		void PublishSpectrum(const AnalysisResult& result);
		bool SyncSeekGeneration();

		std::thread m_AnalysisThread;
		std::shared_ptr<PcmFeeder> m_Feeder;
		const PlaybackService* m_Playback = nullptr;
		std::unique_ptr<AnalysisPipeline> m_Pipeline;
		std::shared_ptr<AudioData> m_AudioSource;
		std::unique_ptr<RingBuffer<float>> m_AnalysisBuffer;
		
		OfflineAnalyser* m_OfflineAnalyser = nullptr;

		AnalysisParams m_Params;

		std::atomic<bool> m_Running{ false };
		std::atomic<bool> m_ResetRequested{ false };

		uint32_t m_SeekGenerationSeen = 0;
		double m_LastAnalysisStreamPos = 0.0;
	};
}
