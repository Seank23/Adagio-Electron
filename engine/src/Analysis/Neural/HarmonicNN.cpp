#include "HarmonicNN.h"
#include "ModelResource.h"

#include <algorithm>
#include <cmath>
#include <limits>


namespace Adagio
{
	namespace
	{
		// Where each input channel reads from: round(36 · log2(h)) bins away, for h = 1/3, 1/2, 1, 2 … 7.
		constexpr int HARMONIC_SHIFTS[HarmonicNN::NUM_HARMONICS] = { -57, -36, 0, 36, 57, 72, 84, 93, 101 };
	}

	HarmonicNN::HarmonicNN()
		: HarmonicNN(LoadModelResource(L"HARMONICS"))
	{}

	HarmonicNN::HarmonicNN(std::span<const unsigned char> modelBytes)
		: m_Model("harmonics", modelBytes)
	{
	}

	float HarmonicNN::ToDb(std::span<const float> magnitudes, std::span<float> outDbValues)
	{
		float loudest = -std::numeric_limits<float>::infinity();
		for (size_t bin = 0; bin < magnitudes.size(); bin++)
		{
			outDbValues[bin] = 20.0f * std::log10(std::max(magnitudes[bin], 1e-6f));
			loudest = std::max(loudest, outDbValues[bin]);
		}
		return loudest;
	}

	std::vector<float> HarmonicNN::LoudnessLevels(std::span<const float> loudestBinDb)
	{
		const int numFrames = (int)loudestBinDb.size();
		std::vector<float> levels(numFrames);
		for (int frame = 0; frame < numFrames; frame++)
		{
			const int first = std::max(0, frame - LEVEL_FRAMES);
			const int last = std::min(numFrames - 1, frame + LEVEL_FRAMES);
			levels[frame] = *std::max_element(loudestBinDb.begin() + first, loudestBinDb.begin() + last + 1);
		}
		return levels;
	}

	void HarmonicNN::Run(std::span<const float> spectrumDb, std::span<const float> loudnessLevels, int firstFrame, int frameCount, std::span<float> outResults) const
	{
		const int totalFrames = (int)(spectrumDb.size() / NUM_BINS);
		const int inputStart = std::max(0, firstFrame - CONTEXT_FRAMES);
		const int inputEnd = std::min(totalFrames, firstFrame + frameCount + CONTEXT_FRAMES);
		const int numInputFrames = inputEnd - inputStart;

		std::vector<float> features = BuildFeatures(spectrumDb, loudnessLevels, inputStart, numInputFrames);
		std::vector<float> presenceValues((size_t)numInputFrames * NUM_BINS);
		const int64_t featuresShape[] = { numInputFrames, NUM_BINS, NUM_HARMONICS };
		const int64_t presenceValuesShape[] = { numInputFrames, NUM_BINS };
		m_Model.Run(ONNXPayload{ features, featuresShape, presenceValues, presenceValuesShape });

		const int skippedFrames = firstFrame - inputStart;
		std::copy_n(presenceValues.begin() + (size_t)skippedFrames * NUM_BINS, (size_t)frameCount * NUM_BINS, outResults.begin());
	}

	std::vector<float> HarmonicNN::BuildFeatures(std::span<const float> spectrumDb, std::span<const float> loudnessLevels, int firstFrame, int frameCount)
	{
		std::vector<float> features((size_t)frameCount * NUM_BINS * NUM_HARMONICS, 0.0f);
		float scaled[NUM_BINS];

		for (int frame = 0; frame < frameCount; frame++)
		{
			const int currentFrame = firstFrame + frame;
			for (int bin = 0; bin < NUM_BINS; bin++)
			{
				const float belowLevel = spectrumDb[(size_t)currentFrame * NUM_BINS + bin] - loudnessLevels[currentFrame];
				scaled[bin] = std::clamp(belowLevel / 80.0f + 1.0f, 0.0f, 1.2f);
			}

			float* frameFeatures = &features[(size_t)frame * NUM_BINS * NUM_HARMONICS];
			for (int bin = 0; bin < NUM_BINS; bin++)
			{
				for (int harmonic = 0; harmonic < NUM_HARMONICS; harmonic++)
				{
					const int sourceBin = bin + HARMONIC_SHIFTS[harmonic];
					if (sourceBin >= 0 && sourceBin < NUM_BINS)
						frameFeatures[bin * NUM_HARMONICS + harmonic] = scaled[sourceBin];
				}
			}
		}

		return features;
	}
}