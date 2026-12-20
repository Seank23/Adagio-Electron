#pragma once
#include "../AnalysisStage.h"
#include "../AnalysisPipeline.h"
#include "../AnalysisUtils.h"
#include "../Neural/FundamentalMap.h"
#include "../OfflineAnalyser.h"

#include <algorithm>

namespace Adagio
{
	struct NeuralHarmonicSuppressorSettings
	{
		float STRENGTH = 1.0f;
		float MASK_LOW = 0.05f;
		float MASK_HIGH = 0.3f;
		int MATCH_CENTS = 50;
		float ROOT_DB = 3.0f;
		int HARMONICS = 7;
		std::string SUPPRESS_OCTAVES = "Yes";

		NLOHMANN_DEFINE_TYPE_INTRUSIVE_WITH_DEFAULT(NeuralHarmonicSuppressorSettings, STRENGTH, MASK_LOW, MASK_HIGH, MATCH_CENTS, ROOT_DB, HARMONICS, SUPPRESS_OCTAVES)
	};

	class NeuralHarmonicSuppressor : public ConfigurableStage<NeuralHarmonicSuppressorSettings>
	{
	public:
		static constexpr std::string_view Name = "NeuralHarmonicSuppressor";
		std::string_view GetStageName() const override { return Name; }

		std::vector<std::string_view> RequiredOfflineAnalysis() const override { return { FundamentalMap::Name }; }

		virtual void Execute(AnalysisContext* context) override
		{
			const OfflineAnalyser* offlineAnalyser = context->Frame.OfflineAnalyser;
			const FundamentalMap* fundamentalMap = offlineAnalyser ? offlineAnalyser->Find<FundamentalMap>() : nullptr;
			const double time = context->Frame.Timestamp;

			if (fundamentalMap == nullptr || m_Settings.STRENGTH <= 0.0f || !context->FreqAxis || !context->FreqAxis->IsLog() || !fundamentalMap->Covers(time))
				return;

			const kfr::univector<float>& originalSpectrum = context->Magnitudes;
			if (originalSpectrum.size() < 3)
				return;

			kfr::univector<float> suppressedSpectrum = originalSpectrum;
			const FrequencyAxis& axis = *context->FreqAxis;
			const float rootFloor = AnalysisUtils::Median(originalSpectrum, 0, originalSpectrum.size() - 1) * std::pow(10.0f, m_Settings.ROOT_DB / 20.0f);

			for (int bin = 0; bin < (int)suppressedSpectrum.size(); bin++)
			{
				if (!AnalysisUtils::IsLocalMax(suppressedSpectrum, bin))
					continue;

				const float peakFreq = axis.BinToHz(AnalysisUtils::ParabolicInterpolation(suppressedSpectrum, bin));
				if (!HasRootBelow(axis, originalSpectrum, rootFloor, peakFreq))
					continue;

				const float fundamentalPresence = fundamentalMap->At(time, axis.BinToHz((float)bin));
				const float gain = 1.0f - m_Settings.STRENGTH * (1.0f - KeepFraction(fundamentalPresence));
				if (gain < 1.0f)
				{
					std::pair<int, int> hill = AnalysisUtils::FindSpectrumHill(suppressedSpectrum, bin);
					AnalysisUtils::AttenuateHill(suppressedSpectrum, hill, gain);
				}
			}
			context->Magnitudes = std::move(suppressedSpectrum);
		}

		virtual AnalysisStageType GetType() const override
		{
			return AnalysisStageType::Processor;
		}

	protected:
		virtual nlohmann::json BuildSettingsSchema() const override
		{
			return nlohmann::json::parse(R"({
				"STRENGTH": {
					"name": "Suppression Strength",
					"type": "float",
					"min": 0.0,
					"max": 1.0
				},
				"MASK_LOW": {
					"name": "Remove Below",
					"type": "float",
					"min": 0.0,
					"max": 1.0
				},
				"MASK_HIGH": {
					"name": "Keep Above",
					"type": "float",
					"min": 0.0,
					"max": 1.0
				},
				"MATCH_CENTS": {
					"name": "Match Tolerance",
					"type": "int",
					"unit": "\u00a2",
					"min": 5,
					"max": 50
				},
				"ROOT_DB": {
					"name": "Root Threshold",
					"type": "float",
					"unit": "dB",
					"min": 0.0,
					"max": 40.0
				},
				"HARMONICS": {
					"name": "Number of Harmonics",
					"type": "int",
					"min": 0,
					"max": 11
				},
				"SUPPRESS_OCTAVES": {
					"name": "Suppress Octaves",
					"type": "enum",
					"options": ["Yes", "No"]
				}
			})");
		}

	private:
		bool HasRootBelow(const FrequencyAxis& axis, const kfr::univector<float>& spectrum, float rootFloor, float peakFreq) const
		{
			const float tolerance = std::pow(2.0f, (float)m_Settings.MATCH_CENTS / 1200.0f);
			for (int harmonic = 2; harmonic <= m_Settings.HARMONICS + 1; harmonic++)
			{
				const bool isOctave = (harmonic & (harmonic - 1)) == 0;
				if (isOctave && m_Settings.SUPPRESS_OCTAVES == "No")
					continue;

				const float rootFreq = peakFreq / harmonic;
				const int lowestBin = std::max(1, (int)std::floor(axis.HzToFractionalBin(rootFreq / tolerance)));
				const int highestBin = std::min((int)spectrum.size() - 2, (int)std::ceil(axis.HzToFractionalBin(rootFreq * tolerance)));

				for (int bin = lowestBin; bin <= highestBin; bin++)
				{
					if (!AnalysisUtils::IsLocalMax(spectrum, bin) || spectrum[bin] < rootFloor)
						continue;

					const float candidateFreq = axis.BinToHz(AnalysisUtils::ParabolicInterpolation(spectrum, bin));
					if (std::abs(1200.0f * std::log2(candidateFreq / rootFreq)) <= m_Settings.MATCH_CENTS)
						return true;
				}
			}
			return false;
		}

		float KeepFraction(float value) const
		{
			if (m_Settings.MASK_HIGH <= m_Settings.MASK_LOW)
				return value >= m_Settings.MASK_LOW ? 1.0f : 0.0f;
			return std::clamp((value - m_Settings.MASK_LOW) / (m_Settings.MASK_HIGH - m_Settings.MASK_LOW), 0.0f, 1.0f);
		}
	};
}
