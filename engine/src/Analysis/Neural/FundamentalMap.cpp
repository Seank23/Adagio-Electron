#include "FundamentalMap.h"
#include "HarmonicNN.h"
#include "../AnalysisPipeline.h"
#include "../AudioFrame.h"
#include "../Stages/CQTProcessor.h"
#include "../OfflineProcessor.h"

#include <algorithm>
#include <cmath>
#include <span>

namespace Adagio
{
	namespace
	{
		const HarmonicNN& SharedNeuralNet()
		{
			static const HarmonicNN nn;
			return nn;
		}

		CQTProcessor MakeCqt()
		{
			CQTProcessor cqt;
			cqt.ApplySettings(nlohmann::json{
				{ "WINDOW", "Hann" },
				{ "MIN_FREQ", 55.0f },
				{ "MAX_FREQ", 4000.0f },
				{ "BINS_PER_OCTAVE", "36" },
				{ "FILTER_SCALE", 1.0f },
				{ "HIGH_FREQ_SMOOTHING", 0.0f },
			});
			return cqt;
		}

		uint8_t ToByte(float value)
		{
			return (uint8_t)std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f);
		}
	}

	void FundamentalMap::BuildUniform(double seconds, float presence)
	{
		Prepare((size_t)(seconds * SAMPLE_RATE));
		std::fill(m_FundementalPresence.begin(), m_FundementalPresence.end(), ToByte(presence));

		for (int chunk = 0; chunk < m_NumChunks; chunk++)
			m_ChunkReady[chunk].store(true, std::memory_order_release);
	}

	void FundamentalMap::Run(std::span<const float> samples, std::stop_token stopToken)
	{
		Prepare(samples.size());

		constexpr int BLOCK_FRAMES = 64;
		std::vector<CQTProcessor> workers(WorkerCount(), MakeCqt());
		int count = (m_NumFrames + BLOCK_FRAMES - 1) / BLOCK_FRAMES;
		Parallelise(count, stopToken, [&](int worker, int block)
			{
				ComputeSpectra(samples, block * BLOCK_FRAMES, std::min(m_NumFrames, (block + 1) * BLOCK_FRAMES), workers[worker]);
			});

		if (stopToken.stop_requested())
			return;

		m_Levels = HarmonicNN::LoudnessLevels(m_LoudestBinDb);
		Parallelise(m_NumChunks, stopToken, [&](int, int chunk) { ComputeChunk(chunk); });
	}

	void FundamentalMap::OnRunEnded(const std::string & error)
	{
		for (int chunk = 0; chunk < m_NumChunks; chunk++)
		{
			if (m_ChunkReady[chunk].load(std::memory_order_acquire))
				continue;

			const int firstFrame = chunk * CHUNK_FRAMES;
			const int frameCount = std::min(CHUNK_FRAMES, m_NumFrames - firstFrame);
			std::fill_n(m_FundementalPresence.begin() + (size_t)firstFrame * HarmonicNN::NUM_BINS, (size_t)frameCount * HarmonicNN::NUM_BINS, (uint8_t)255);

			m_ChunkReady[chunk].store(true, std::memory_order_release);
			m_ChunkReady[chunk].notify_all();
		}
		m_Prepared.store(true, std::memory_order_release);
		m_Prepared.notify_all();
	}

	void FundamentalMap::WaitFor(double seconds) const
	{
		m_Prepared.wait(false, std::memory_order_acquire);
		if (m_NumFrames > 0)
			m_ChunkReady[FrameAt(seconds) / CHUNK_FRAMES].wait(false, std::memory_order_acquire);
	}

	bool FundamentalMap::Covers(double seconds) const
	{
		if (!m_Prepared.load(std::memory_order_acquire) || m_NumFrames == 0)
			return false;
		return m_ChunkReady[FrameAt(seconds) / CHUNK_FRAMES].load(std::memory_order_acquire);
	}

	float FundamentalMap::At(double seconds, float hz) const
	{
		if (hz <= 0.0)
			return 1.0f;
		const int centreBin = m_FreqAxis.HzToBin(hz);
		if (centreBin < 0 || centreBin >= HarmonicNN::NUM_BINS)
			return 1.0f;

		const uint8_t* framePresence = m_FundementalPresence.data() + (size_t)FrameAt(seconds) * HarmonicNN::NUM_BINS;
		uint8_t largest = 0;
		for (int bin = std::max(0, centreBin - 1); bin <= std::min(HarmonicNN::NUM_BINS - 1, centreBin + 1); bin++)
			largest = std::max(largest, framePresence[bin]);

		return largest / 255.0f;
	}

	void FundamentalMap::Prepare(size_t sampleCount)
	{
		const int numFrames = (int)(sampleCount / HOP_SIZE) + 1;
		const int numChunks = (numFrames + CHUNK_FRAMES - 1) / CHUNK_FRAMES;

		m_SpectrumDb.assign((size_t)numFrames * HarmonicNN::NUM_BINS, 0.0f);
		m_LoudestBinDb.assign(numFrames, 0.0f);
		m_FundementalPresence.assign((size_t)numFrames * HarmonicNN::NUM_BINS, 255);
		m_ChunkReady = std::make_unique<std::atomic<bool>[]>(numChunks);

		m_NumFrames = numFrames;
		m_NumChunks = numChunks;
		m_Prepared.store(true, std::memory_order_release);
		m_Prepared.notify_all();
	}

	void FundamentalMap::ComputeSpectra(std::span<const float> samples, int startFrame, int endFrame, CQTProcessor & processor)
	{
		AudioFrame audioFrame;
		audioFrame.SampleRate = SAMPLE_RATE;
		AnalysisContext context{ audioFrame };
		context.Samples.resize(FRAME_LENGTH);

		for (int frame = startFrame; frame < endFrame; frame++)
		{
			const size_t startSample = (size_t)std::max(0, frame * HOP_SIZE - FRAME_LENGTH / 2);
			const size_t available = startSample < samples.size() ? std::min((size_t)FRAME_LENGTH, samples.size() - startSample) : 0;

			std::fill(context.Samples.begin(), context.Samples.end(), 0.0f);
			if (available > 0)
				std::copy_n(samples.begin() + startSample, available, context.Samples.begin());

			processor.Execute(&context);
			const std::span<const float> magnitudes(context.Magnitudes.data(), context.Magnitudes.size());
			const std::span<float> frameDb(m_SpectrumDb.data() + (size_t)frame * HarmonicNN::NUM_BINS, HarmonicNN::NUM_BINS);
			m_LoudestBinDb[frame] = HarmonicNN::ToDb(magnitudes, frameDb);
		}
	}

	void FundamentalMap::ComputeChunk(int chunk)
	{
		const int startFrame = chunk * CHUNK_FRAMES;
		const int frameCount = std::min(CHUNK_FRAMES, m_NumFrames - startFrame);
		std::vector<float> presence((size_t)frameCount * HarmonicNN::NUM_BINS);

		SharedNeuralNet().Run(m_SpectrumDb, m_Levels, startFrame, frameCount, presence);

		uint8_t* destination = m_FundementalPresence.data() + (size_t)startFrame * HarmonicNN::NUM_BINS;
		for (size_t i = 0; i < presence.size(); i++)
			destination[i] = ToByte(presence[i]);

		m_ChunkReady[chunk].store(true, std::memory_order_release);
		m_ChunkReady[chunk].notify_all();
	}

	int FundamentalMap::FrameAt(double seconds) const
	{
		const int frame = (int)std::lround(seconds * SAMPLE_RATE / HOP_SIZE);
		return std::clamp(frame, 0, m_NumFrames - 1);
	}
}