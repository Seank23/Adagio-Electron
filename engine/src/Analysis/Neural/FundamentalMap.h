#pragma once
#include "../FrequencyAxis.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>
#include <stop_token>
#include <thread>

namespace Adagio
{
	class CQTProcessor;

	class FundamentalMap
	{
	public:
		static constexpr int SAMPLE_RATE = 8000;
		static constexpr int FRAME_LENGTH = 8192;
		static constexpr int HOP_SIZE = 256;          // 32 ms
		static constexpr int CHUNK_FRAMES = 128;      // frames the network runs on at once: about 4 s

		void Build(std::vector<float> samples);
		void BuildUniform(double seconds, float presence);

		void StartAsync(std::vector<float> samples);
		void WaitFor(double seconds) const;

		bool Covers(double seconds) const;
		float At(double seconds, float hz) const;

	private:
		void Prepare(std::vector<float> samples);
		void ComputeSpectra(int startFrame, int endFrame, CQTProcessor& processor);
		void ComputeChunk(int chunk);
		void BuildInBackground(std::stop_token stoptoken);
		void ReleaseUnfinishedChunks();

		int FrameAt(double seconds) const;

		const LogFrequencyAxis m_FreqAxis{ 55.0f, 36 };
		std::vector<float> m_Samples;
		int m_NumFrames = 0, m_NumChunks = 0;
		std::vector<float> m_SpectrumDb, m_LoudestBinDb, m_Levels;
		std::vector<uint8_t> m_FundementalPresence;
		std::unique_ptr<std::atomic<bool>[]> m_ChunkReady;

		std::jthread m_Builder;
	};
}