#pragma once

#include <kfr/base/univector.hpp>
#include <kfr/dft.hpp>

#include <span>
#include <vector>

namespace Adagio
{
	class LogMelSpectrogram
	{
	public:
		// Values from Beat This!
		static constexpr int SAMPLE_RATE = 22050;
		static constexpr int FFT_SIZE = 1024;
		static constexpr int HOP_SIZE = 441;
		static constexpr int BANDS = 128;
		static constexpr float MIN_HZ = 30.0f;
		static constexpr float MAX_HZ = 11000.0f;

		LogMelSpectrogram();

		static int FrameCount(size_t numSamples) { return (int)(numSamples / HOP_SIZE) + 1; }

		void Compute(std::span<const float> samples, int startFrame, int endFrame, std::span<float> outBands);

	private:
		struct Band
		{
			int StartBin = 0;
			std::vector<float> Weights;
		};

		kfr::univector<float> m_Window;
		std::vector<Band> m_Bands;
		kfr::dft_plan_real<float> m_Plan;
		kfr::univector<kfr::u8> m_TempBuffer;
		kfr::univector<float> m_Frame;
		kfr::univector<kfr::complex<float>> m_Spectrum;
		std::vector<float> m_Magnitudes;
	};
}