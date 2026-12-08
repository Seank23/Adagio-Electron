#include "HarmonicNN.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <immintrin.h>

namespace Adagio
{
	extern const unsigned char HarmonicNNModel[];
	extern const std::size_t HarmonicNNModelSize;

	namespace
	{
		constexpr char MODEL_MAGIC[4] = { 'A', 'H', 'N', '1' };
		constexpr uint32_t MODEL_FORMAT_VERSION = 1;
		constexpr size_t HEADER_BYTES = 12;

		// Where each input channel reads from: round(36 · log2(h)) bins away, for h = 1/3, 1/2, 1, 2 … 7.
		constexpr int HARMONIC_SHIFTS[HarmonicNN::NUM_HARMONICS] = { -57, -36, 0, 36, 57, 72, 84, 93, 101 };

		constexpr HarmonicNN::LayerShape LAYER_SHAPES[] = {
			{ HarmonicNN::NUM_HARMONICS, HarmonicNN::CHANNELS, 3, 5 },
			{ HarmonicNN::CHANNELS, HarmonicNN::CHANNELS, 3, 9 },
			{ HarmonicNN::CHANNELS, HarmonicNN::CHANNELS, 3, 25 },
			{ HarmonicNN::CHANNELS, HarmonicNN::CHANNELS, 3, 9 },
			{ HarmonicNN::CHANNELS, 1, 1, 3 },
		};

		constexpr size_t WeightCount(const HarmonicNN::LayerShape& layer)
		{
			return (size_t)layer.KernelFrames * layer.KernelBins * layer.InChannels * layer.OutChannels;
		}

		constexpr size_t ExpectedValueCount()
		{
			size_t count = 0;
			for (const HarmonicNN::LayerShape& layer : LAYER_SHAPES)
				count += WeightCount(layer) + layer.OutChannels; // weights + biases
			return count;
		}
		static_assert(ExpectedValueCount() == 136641, "export.py writes 136,641 values");

		uint32_t ReadUint32(const unsigned char* bytes)
		{
			uint32_t value;
			std::memcpy(&value, bytes, sizeof(value));
			return value;
		}
	}

	HarmonicNN::HarmonicNN()
		: HarmonicNN(std::span<const unsigned char>(HarmonicNNModel, HarmonicNNModelSize))
	{}

	HarmonicNN::HarmonicNN(std::span<const unsigned char> modelBytes)
	{
		if (modelBytes.size() < HEADER_BYTES || std::memcmp(modelBytes.data(), MODEL_MAGIC, sizeof(MODEL_MAGIC)) != 0)
			throw std::runtime_error("HarmonicNN: invalid model file");
		if (ReadUint32(modelBytes.data() + 4) != MODEL_FORMAT_VERSION)
			throw std::runtime_error("HarmonicNN: unsupported model format version");
		const uint32_t valueCount = ReadUint32(modelBytes.data() + 8);
		if (valueCount != ExpectedValueCount() || modelBytes.size() != HEADER_BYTES + (size_t)valueCount * sizeof(float))
			throw std::runtime_error("HarmonicNN: model file has unexpected size");

		m_ModelValues.resize(valueCount);
		std::memcpy(m_ModelValues.data(), modelBytes.data() + HEADER_BYTES, (size_t)valueCount * sizeof(float));

		const float* nextValue = m_ModelValues.data();
		for (size_t i = 0; i < std::size(LAYER_SHAPES); i++)
		{
			const LayerShape& shape = LAYER_SHAPES[i];
			Layer layer;
			if (i == 0)
				layer.Kind = LayerKind::First;
			else if (i == std::size(LAYER_SHAPES) - 1)
				layer.Kind = LayerKind::Last;
			else
				layer.Kind = LayerKind::Body;

			layer.Shape = shape;
			layer.Weights = nextValue;
			nextValue += WeightCount(shape);
			layer.Biases = nextValue;
			nextValue += shape.OutChannels;
			m_Layers.push_back(layer);
		}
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

		std::vector<float> current;
		std::vector<float> next;
		BuildFeatures(spectrumDb, loudnessLevels, inputStart, numInputFrames, current);

		for (const Layer& layer : m_Layers)
		{
			if (layer.Shape.OutChannels == CHANNELS)
				ApplyWideLayer(layer, current, next, numInputFrames);
			else
				ApplyLayer(layer, current, next, numInputFrames);
			std::swap(current, next);
		}

		const int skippedFrames = firstFrame - inputStart;
		for (int frame = 0; frame < frameCount; frame++)
		{
			for (int bin = 0; bin < NUM_BINS; bin++)
			{
				const float logit = current[(size_t)(skippedFrames + frame) * NUM_BINS + bin];
				outResults[(size_t)frame * NUM_BINS + bin] = 1.0f / (1.0f + std::exp(-logit)); // sigmoid
			}
		}
	}

	void HarmonicNN::BuildFeatures(std::span<const float> spectrumDb, std::span<const float> loudnessLevels, int firstFrame, int frameCount, std::vector<float>& outFeatures)
	{
		outFeatures.assign((size_t)frameCount * NUM_BINS * NUM_HARMONICS, 0.0f);
		float scaled[NUM_BINS];

		for (int frame = 0; frame < frameCount; frame++)
		{
			const int currentFrame = firstFrame + frame;
			for (int bin = 0; bin < NUM_BINS; bin++)
			{
				const float belowLevel = spectrumDb[(size_t)currentFrame * NUM_BINS + bin] - loudnessLevels[currentFrame];
				scaled[bin] = std::clamp(belowLevel / 80.0f + 1.0f, 0.0f, 1.2f);
			}

			float* frameFeatures = &outFeatures[(size_t)frame * NUM_BINS * NUM_HARMONICS];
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
	}

	void HarmonicNN::ApplyLayer(const Layer& layer, const std::vector<float>& input, std::vector<float>& output, int numFrames)
	{
		LayerShape shape = layer.Shape;
		const int inChannels = shape.InChannels;
		const int outChannels = shape.OutChannels;
		const int frameReach = shape.KernelFrames / 2;
		const int binReach = shape.KernelBins / 2;
		output.resize((size_t)numFrames * NUM_BINS * outChannels);

		for (int frame = 0; frame < numFrames; frame++)
		{
			for (int bin = 0; bin < NUM_BINS; bin++)
			{
				float* sums = &output[((size_t)frame * NUM_BINS + bin) * outChannels];
				std::copy_n(layer.Biases, outChannels, sums);

				for (int kernelFrame = 0; kernelFrame < shape.KernelFrames; kernelFrame++)
				{
					const int sourceFrame = frame + kernelFrame - frameReach;
					if (sourceFrame < 0 || sourceFrame >= numFrames)
						continue;

					for (int kernelBin = 0; kernelBin < shape.KernelBins; kernelBin++)
					{
						const int sourceBin = bin + kernelBin - binReach;
						if (sourceBin < 0 || sourceBin >= NUM_BINS)
							continue;

						const float* inputs = &input[((size_t)sourceFrame * NUM_BINS + sourceBin) * inChannels];
						const float* weights = layer.Weights + (size_t)(kernelFrame * shape.KernelBins + kernelBin) * inChannels * outChannels;

						for (int in = 0; in < inChannels; in++)
						{
							for (int out = 0; out < outChannels; out++)
								sums[out] += inputs[in] * weights[in * outChannels + out];
						}
					}
				}

				if (layer.Kind == LayerKind::Last)
					continue;

				const float* lastInput = &input[((size_t)frame * NUM_BINS + bin) * inChannels];
				for (int out = 0; out < outChannels; out++)
				{
					sums[out] = std::max(sums[out], 0.0f); // ReLU
					if (layer.Kind == LayerKind::Body)
						sums[out] += lastInput[out]; // residual connection
				}
			}
		}
	}
	void HarmonicNN::ApplyWideLayer(const Layer& layer, const std::vector<float>& input, std::vector<float>& output, int numFrames)
	{
		LayerShape shape = layer.Shape;
		const int inChannels = shape.InChannels;
		const int frameReach = shape.KernelFrames / 2;
		const int binReach = shape.KernelBins / 2;
		output.resize((size_t)numFrames * NUM_BINS * CHANNELS);
		const __m256 zero = _mm256_setzero_ps();

		for (int frame = 0; frame < numFrames; frame++)
		{
			for (int bin = 0; bin < NUM_BINS; bin++)
			{
				__m256 sums0to7 = _mm256_loadu_ps(layer.Biases);
				__m256 sums8to15 = _mm256_loadu_ps(layer.Biases + 8);
				__m256 sums16to23 = _mm256_loadu_ps(layer.Biases + 16);
				__m256 sums24to31 = _mm256_loadu_ps(layer.Biases + 24);

				for (int kernelFrame = 0; kernelFrame < shape.KernelFrames; kernelFrame++)
				{
					const int sourceFrame = frame + kernelFrame - frameReach;
					if (sourceFrame < 0 || sourceFrame >= numFrames)
						continue;

					for (int kernelBin = 0; kernelBin < shape.KernelBins; kernelBin++)
					{
						const int sourceBin = bin + kernelBin - binReach;
						if (sourceBin < 0 || sourceBin >= NUM_BINS)
							continue;

						const float* inputs = &input[((size_t)sourceFrame * NUM_BINS + sourceBin) * inChannels];
						const float* weights = layer.Weights + (size_t)(kernelFrame * shape.KernelBins + kernelBin) * inChannels * CHANNELS;

						for (int in = 0; in < inChannels; in++)
						{
							const __m256 inputValue = _mm256_set1_ps(inputs[in]);
							const float* weightRow = weights + in * CHANNELS;

							sums0to7 = _mm256_fmadd_ps(inputValue, _mm256_loadu_ps(weightRow), sums0to7);
							sums8to15 = _mm256_fmadd_ps(inputValue, _mm256_loadu_ps(weightRow + 8), sums8to15);
							sums16to23 = _mm256_fmadd_ps(inputValue, _mm256_loadu_ps(weightRow + 16), sums16to23);
							sums24to31 = _mm256_fmadd_ps(inputValue, _mm256_loadu_ps(weightRow + 24), sums24to31);
						}
					}
				}

				sums0to7 = _mm256_max_ps(sums0to7, zero);
				sums8to15 = _mm256_max_ps(sums8to15, zero);
				sums16to23 = _mm256_max_ps(sums16to23, zero);
				sums24to31 = _mm256_max_ps(sums24to31, zero);

				if (layer.Kind == LayerKind::Body)
				{
					const float* lastInput = &input[((size_t)frame * NUM_BINS + bin) * CHANNELS];
					sums0to7 = _mm256_add_ps(sums0to7, _mm256_loadu_ps(lastInput));
					sums8to15 = _mm256_add_ps(sums8to15, _mm256_loadu_ps(lastInput + 8));
					sums16to23 = _mm256_add_ps(sums16to23, _mm256_loadu_ps(lastInput + 16));
					sums24to31 = _mm256_add_ps(sums24to31, _mm256_loadu_ps(lastInput + 24));
				}

				float* destination = &output[((size_t)frame * NUM_BINS + bin) * CHANNELS];
				_mm256_storeu_ps(destination, sums0to7);
				_mm256_storeu_ps(destination + 8, sums8to15);
				_mm256_storeu_ps(destination + 16, sums16to23);
				_mm256_storeu_ps(destination + 24, sums24to31);
			}
		}
	}
}