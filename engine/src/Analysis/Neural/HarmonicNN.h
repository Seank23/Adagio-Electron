#pragma once
#include <span>
#include <vector>

namespace Adagio
{
	class HarmonicNN
	{
	public:
		struct LayerShape
		{
			int InChannels = 0;
			int OutChannels = 0;
			int KernelFrames = 0;
			int KernelBins = 0;
		};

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
		enum class LayerKind { First, Body, Last };

		struct Layer
		{
			LayerKind Kind = LayerKind::First;
			LayerShape Shape;
			const float* Weights = nullptr;
			const float* Biases = nullptr;
		};

		static void BuildFeatures(std::span<const float> spectrumDb, std::span<const float> loudnessLevels, int firstFrame, int frameCount, std::vector<float>& outFeatures);
		static void ApplyLayer(const Layer& layer, const std::vector<float>& input, std::vector<float>& output, int numFrames);
		static void ApplyWideLayer(const Layer& layer, const std::vector<float>& input, std::vector<float>& output, int numFrames);

		std::vector<float> m_ModelValues;
		std::vector<Layer> m_Layers;
	};
}