#pragma once
#include "NeuralModel.h"

#include <span>
#include <stop_token>
#include <vector>


namespace Adagio
{
	// Beat This! small (Foscarin, Schlüter & Widmer, ISMIR 2024; MIT licence)
	class BeatThisNN
	{
	public:
		static constexpr int MEL_BANDS = 128;
		static constexpr int CHUNK_FRAMES = 1500;
		static constexpr int OVERLAP_FRAMES = 6;

		struct Chunk
		{
			int Start = 0;
			int OwnedStart = 0;
			int OwnedEnd = 0;
		};

		BeatThisNN();
		explicit BeatThisNN(std::span<const unsigned char> modelBytes);

		static std::vector<Chunk> SplitTrack(int numFrames);

		bool RunChunk(std::span<const float> spectrogram, int numFrames, const Chunk& chunk, std::span<float> outLogits, std::stop_token stopToken = {}) const;
		void Run(std::span<const float> spectrogram, int numFrames, std::span<float> outLogits) const;

	private:
		NeuralModel m_Model;
	};
}