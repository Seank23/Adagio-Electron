#pragma once
#include "../OfflineProcessor.h"
#include "../FrequencyAxis.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>
#include <stop_token>

namespace Adagio
{
	class CQTProcessor;

	class FundamentalMap : public OfflineProcessor
	{
	public:
		static constexpr std::string_view Name = "FundamentalMap";
		static constexpr int SAMPLE_RATE = 8000;
		static constexpr int FRAME_LENGTH = 8192;
		static constexpr int HOP_SIZE = 256;          // 32 ms
		static constexpr int CHUNK_FRAMES = 128;      // frames the network runs on at once: about 4 s

		virtual std::string_view GetName() const override { return Name; }
		virtual int GetSampleRate() const override { return SAMPLE_RATE; }

		virtual void Run(std::span<const float> samples, std::stop_token stopToken) override;
		virtual void OnRunEnded(const std::string& error) override;

		virtual void WaitFor(double seconds) const override;

		void BuildUniform(double seconds, float presence);

		bool Covers(double seconds) const;
		float At(double seconds, float hz) const;

	private:
		void Prepare(size_t sampleCount);
		void ComputeSpectra(std::span<const float> samples, int startFrame, int endFrame, CQTProcessor& processor);
		void ComputeChunk(int chunk);

		int FrameAt(double seconds) const;

		const LogFrequencyAxis m_FreqAxis{ 55.0f, 36 };
		std::atomic<bool> m_Prepared{ false };
		int m_NumFrames = 0, m_NumChunks = 0;
		std::vector<float> m_SpectrumDb, m_LoudestBinDb, m_Levels;
		std::vector<uint8_t> m_FundementalPresence;
		std::unique_ptr<std::atomic<bool>[]> m_ChunkReady;
	};
}