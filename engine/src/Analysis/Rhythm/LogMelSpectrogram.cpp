#include "LogMelSpectrogram.h"

#include <kfr/dsp/window.hpp>

#include <algorithm>
#include <cmath>

namespace Adagio
{
	namespace
	{
		constexpr int NUM_BINS = LogMelSpectrogram::FFT_SIZE / 2 + 1;

		constexpr float LINEAR_HZ_PER_MEL = 200.0f / 3.0f;
		constexpr float LOG_START_HZ = 1000.0f;
		constexpr float LOG_START_MEL = LOG_START_HZ / LINEAR_HZ_PER_MEL;
		const float LOG_STEP = std::log(6.4f) / 27.0f;

		float HzToMel(float hz)
		{
			return hz < LOG_START_HZ ? hz / LINEAR_HZ_PER_MEL : LOG_START_MEL + std::log(hz / LOG_START_HZ) / LOG_STEP;
		}

		float MelToHz(float mel)
		{
			return mel < LOG_START_MEL ? mel * LINEAR_HZ_PER_MEL : LOG_START_HZ * std::exp(LOG_STEP * (mel - LOG_START_MEL));
		}

		float ReflectSample(std::span<const float> samples, int64_t i)
		{
			const int64_t n = (int64_t)samples.size();
			if (n == 1)
				return samples[0];

			while (i < 0 || i >= n)
				i = i < 0 ? -i : 2 * (n - 1) - i;

			return samples[(size_t)i];
		}
	}

	LogMelSpectrogram::LogMelSpectrogram()
		: m_Plan(FFT_SIZE)
	{
		m_Window = kfr::window<float>(FFT_SIZE, kfr::cwindow_type<kfr::window_type::hann>, 0.0f, kfr::window_symmetry::periodic);

		const float lowMel = HzToMel(MIN_HZ);
		const float highMel = HzToMel(MAX_HZ);
		std::vector<float> corners(BANDS + 2);

		for (int i = 0; i < corners.size(); i++)
			corners[i] = MelToHz(lowMel + (highMel - lowMel) * i / (BANDS + 1));

		m_Bands.resize(BANDS);

		for (int b = 0; b < BANDS; b++)
		{
			const float lower = corners[b], centre = corners[b + 1], upper = corners[b + 2];
			Band& band = m_Bands[b];
			band.StartBin = -1;

			for (int bin = 0; bin < NUM_BINS; bin++)
			{
				const float hz = (float)(SAMPLE_RATE / 2) * bin / (NUM_BINS - 1);
				const float weight = std::max(0.0f, std::min((hz - lower) / (centre - lower), (upper - hz) / (upper - centre)));

				if (weight <= 0.0f)
				{
					if (band.StartBin >= 0)
						break;
					continue;
				}

				if (band.StartBin < 0)
					band.StartBin = bin;

				band.Weights.resize(bin - band.StartBin + 1, 0.0f);
				band.Weights.back() = weight;
			}

			if (band.StartBin < 0)
				band.StartBin = 0;
		}

		m_TempBuffer.resize(m_Plan.temp_size);
		m_Frame.resize(FFT_SIZE);
		m_Spectrum.resize(m_Plan.complex_size());
		m_Magnitudes.resize(NUM_BINS);
	}

	void LogMelSpectrogram::Compute(std::span<const float> samples, int startFrame, int endFrame, std::span<float> outBands)
	{
		const float scale = 1.0f / std::sqrt((float)FFT_SIZE);

		for (int frame = startFrame; frame < endFrame; frame++)
		{
			const int64_t startSample = (int64_t)frame * HOP_SIZE - FFT_SIZE / 2;
			const bool inRange = startSample >= 0 && startSample + FFT_SIZE <= (int64_t)samples.size();

			for (int n = 0; n < FFT_SIZE; n++)
				m_Frame[n] = (inRange ? samples[(size_t)(startSample + n)] : ReflectSample(samples, startSample + n)) * m_Window[n];

			m_Plan.execute(m_Spectrum, m_Frame, m_TempBuffer);

			for (int bin = 0; bin < NUM_BINS; bin++)
				m_Magnitudes[bin] = std::abs(m_Spectrum[bin]) * scale;

			float* bands = outBands.data() + (size_t)(frame - startFrame) * BANDS;
			for (int b = 0; b < BANDS; b++)
			{
				const Band& band = m_Bands[b];
				float sum = 0.0f;

				for (size_t i = 0; i < band.Weights.size(); i++)
					sum += band.Weights[i] * m_Magnitudes[band.StartBin + i];

				bands[b] = std::log1p(1000.0f * sum);
			}
		}
	}
}