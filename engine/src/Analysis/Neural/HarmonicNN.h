#pragma once
#include "NeuralModel.h"

#include <span>
#include <vector>

namespace Adagio
{
	class HarmonicNN
	{
	public:
		static constexpr int NUM_BINS = 223;
		static constexpr int NUM_HARMONICS = 9;
		static constexpr int CHANNELS = 32;
		static constexpr int CONTEXT_FRAMES = 4;
		static constexpr int LEVEL_FRAMES = 94;

		HarmonicNN();
		explicit HarmonicNN(std::span<const unsigned char> modelBytes);

		static float ToDb(std::span<const float> magnitudes, std::span<float> outDbValues);
		static std::vector<float> LoudnessLevels(std::span<const float> loudestBinDb);

		void Run(std::span<const float> spectrumDb, std::span<const float> loudnessLevels, int firstFrame, int frameCount, std::span<float> outResults) const;

	private:
		static std::vector<float> BuildFeatures(std::span<const float> spectrumDb, std::span<const float> loudnessLevels, int firstFrame, int frameCount);

		NeuralModel m_Model;
	};
}