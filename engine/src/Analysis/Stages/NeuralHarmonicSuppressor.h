#pragma once
#include "../AnalysisStage.h"
#include "../AnalysisPipeline.h"
#include "../AnalysisUtils.h"
#include "../Neural/FundamentalMap.h"

#include <algorithm>

namespace Adagio
{
	struct NeuralHarmonicSuppressorSettings
	{
		float STRENGTH = 1.0f;
		float MASK_LOW = 0.05f;
		float MASK_HIGH = 0.3f;
		int MATCH_CENTS = 30;
		float ROOT_DB = 12.0f;

		NLOHMANN_DEFINE_TYPE_INTRUSIVE_WITH_DEFAULT(NeuralHarmonicSuppressorSettings, STRENGTH, MASK_LOW, MASK_HIGH, MATCH_CENTS, ROOT_DB)
	};

	class NeuralHarmonicSuppressor : public ConfigurableStage<NeuralHarmonicSuppressorSettings>
	{
	private:
		static constexpr std::array<int, 4> HARMONICS = { 3, 5, 6, 7 };

	public:
		static constexpr std::string_view Name = "NeuralHarmonicSuppressor";
		std::string_view GetStageName() const override { return Name; }

		virtual void Execute(AnalysisContext* context) override
		{
			const FundamentalMap* fundamentalMap = context->Frame.FundamentalMap;
			const double time = context->Frame.Timestamp;

			if (fundamentalMap == nullptr || m_Settings.STRENGTH <= 0.0f || !context->FreqAxis || !context->FreqAxis->IsLog())
				return;

			const kfr::univector<float>& originalSpectrum = context->Magnitudes;
			if (originalSpectrum.size() < 3)
				return;

			kfr::univector<float> suppressedSpectrum = originalSpectrum;
			const FrequencyAxis& axis = *context->FreqAxis;
			const float rootFloor = AnalysisUtils::Median(originalSpectrum, 0, originalSpectrum.size() - 1) * std::pow(10.0f, m_Settings.ROOT_DB / 20.0f);

			for (int bin = 0; bin < (int)suppressedSpectrum.size(); bin++)
			{
				if (AnalysisUtils::IsLocalMax(suppressedSpectrum, bin))
					continue;

				const float peakFreq = axis.BinToHz(AnalysisUtils::ParabolicInterpolation(suppressedSpectrum, bin));
				if (!HasRootBelow(axis, suppressedSpectrum, rootFloor, peakFreq))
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
				}
			})");
		}

	private:
		bool HasRootBelow(FrequencyAxis axis, kfr::univector<float>& spectrum, float rootFloor, float peakFreq)
		{

		}

		float KeepFraction(float value)
		{

		}
	};
}
