#pragma once
#include "../AnalysisStage.h"
#include "../AnalysisPipeline.h"
#include "../AnalysisUtils.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace Adagio
{
	struct KeyDetectorSettings
	{
		float ROLLING_WINDOW = 20.0f;
		std::string ALGORITHM = "Krumhansl";
		float CHORD_ROOT_WEIGHT = 1.0f;
		std::string DETECT_MODES = "No";
		float TONIC_MARGIN = 0.3f;
		float MODE_WARM_UP = 30.0f;
		float SCALE_CHANGE_HOLD = 15.0f;
		float MODE_RATIO = 1.5f;

		NLOHMANN_DEFINE_TYPE_INTRUSIVE_WITH_DEFAULT(KeyDetectorSettings, ROLLING_WINDOW, ALGORITHM, CHORD_ROOT_WEIGHT, DETECT_MODES, TONIC_MARGIN, MODE_WARM_UP, SCALE_CHANGE_HOLD, MODE_RATIO)
	};

	class KeyDetector : public ConfigurableStage<KeyDetectorSettings>
	{
	private:
		static constexpr float PRUNE_THRESHOLD = 1e-6f;
		static constexpr double MIN_HISTOGRAM_VARIANCE = 1e-12;
		static constexpr double MIN_MODE_SHARE = 0.02;
		static constexpr int IONIAN = 0;
		static constexpr int AEOLIAN = 5;

		// The major scale's steps, and the modes on its first six degrees (Locrian, with no perfect fifth, is never a tonic).
		static constexpr std::array<int, 7> MajorSteps = { 0, 2, 4, 5, 7, 9, 11 };
		static constexpr std::array<std::string_view, 6> DegreeModes = { "Ionian", "Dorian", "Phrygian", "Lydian", "Mixolydian", "Aeolian" };
		// For each degree: the note that tells its mode apart and the plain mode's note in its place, in semitones above the tonic.
		static constexpr std::array<std::array<int, 2>, 6> TellingNotes = { {
			{ -1, -1 }, { 9, 8 }, { 1, 2 }, { 6, 5 }, { 10, 11 }, { -1, -1 }
		} };

		// Krumhansl-Kessler probe-tone ratings, indexed by semitones above the tonic.
		static constexpr std::array<double, 12> KrumhanslMajor = {
			6.35, 2.23, 3.48, 2.33, 4.38, 4.09,
			2.52, 5.19, 2.39, 3.66, 2.29, 2.88
		};
		static constexpr std::array<double, 12> KrumhanslMinor = {
			6.33, 2.68, 3.52, 5.38, 2.60, 3.53,
			2.54, 4.75, 3.98, 2.69, 3.34, 3.17
		};

		const std::map<int, std::array<int, 7>> Scales = {
			{ 0,{ 0, 2, 4, 5, 7, 9, 11 } }, // C major
			{ 1,{ 1, 3, 5, 6, 8, 10, 0 } }, // C# major
			{ 2,{ 2, 4, 6, 7, 9, 11, 1 } }, // D major
			{ 3,{ 3, 5, 7, 8, 10, 0, 2 } }, // D# major
			{ 4,{ 4, 6, 8, 9, 11, 1, 3 } }, // E major
			{ 5,{ 5, 7, 9, 10, 0, 2, 4 } }, // F major
			{ 6,{ 6, 8, 10, 11, 1, 3, 5 } }, // F# major
			{ 7,{ 7, 9, 11, 0, 2, 4, 6 } }, // G major
			{ 8,{ 8, 10, 0, 1, 3, 5 ,7 } }, // G# major
			{ 9,{ 9 ,11 ,1 ,2 ,4 ,6 ,8 } }, // A major
			{ 10,{ 10 ,0 ,2 ,3 ,5 ,7 ,9 } }, // A# major
			{ 11,{ 11 ,1 ,3 ,4 ,6 ,8 ,10 } } // B major
		};

	public:
		static constexpr std::string_view Name = "KeyDetector";
		std::string_view GetStageName() const override { return Name; }

		virtual void Execute(AnalysisContext* context) override
		{
			const double dt = context->Frame.DeltaTime;
			const double decay = std::exp(-dt / (m_Settings.ROLLING_WINDOW / 3.0));

			auto& frequencyAccumulator = context->PersistentData->FreqAccumulator;
			auto& noteClassAccumulator = context->PersistentData->NoteClassAccumulator;
			auto& chordRootAccumulator = context->PersistentData->ChordRootAccumulator;

			for (auto& value : noteClassAccumulator)
				value *= decay;
			for (auto& value : chordRootAccumulator)
				value *= decay;

			for (auto it = frequencyAccumulator.begin(); it != frequencyAccumulator.end();)
			{
				it->second *= (float)decay;
				if (it->second < PRUNE_THRESHOLD)
					it = frequencyAccumulator.erase(it);
				else
					++it;
			}

			for (const auto& note : context->Notes)
			{
				const double weight = note.PeakInfo.Score * dt;
				frequencyAccumulator[(int)std::round(note.PeakInfo.Frequency)] += (float)weight;
				noteClassAccumulator[note.Midi % 12] += weight;
			}

			const int chordRoot = context->PersistentData->LastChordRoot;
			if (chordRoot >= 0)
				chordRootAccumulator[chordRoot] += dt;

			context->KeyFrequencyHistogram = frequencyAccumulator;

			std::array<double, 12> notesHistogram = noteClassAccumulator;
			// No notes means no key
			if (Normalise(notesHistogram) <= 0.0)
			{
				context->PredictedKey = KeySignature{};
				return;
			}
			context->PersistentData->KeyHeardSeconds += dt;
			std::array<double, 12> rootsHistogram = chordRootAccumulator;
			Normalise(rootsHistogram);

			if (m_Settings.ALGORITHM == "Krumhansl")
				context->PredictedKey = FindKeyKrumhansl(notesHistogram, rootsHistogram);
			else
				context->PredictedKey = FindKeyScaleMatch(notesHistogram, rootsHistogram, *context->PersistentData, dt);
		}

		virtual AnalysisStageType GetType() const override
		{
			return AnalysisStageType::FeatureExtractor;
		}

	protected:
		virtual nlohmann::json BuildSettingsSchema() const override
		{
			return nlohmann::json::parse(R"({
				"ROLLING_WINDOW": {
					"name": "Rolling Window",
					"type": "float",
					"unit": "s",
					"min": 5.0,
					"max": 50.0
				},
				"ALGORITHM": {
					"name": "Algorithm",
					"type": "enum",
					"options": ["Scale Match", "Krumhansl"]
				},
				"CHORD_ROOT_WEIGHT": {
					"name": "Chord Root Weight",
					"type": "float",
					"min": 0.0,
					"max": 4.0
				},
				"DETECT_MODES": {
					"name": "Detect Modes",
					"type": "enum",
					"options": ["Yes", "No"]
				},
				"TONIC_MARGIN": {
					"name": "Tonic Margin",
					"type": "float",
					"min": 0.0,
					"max": 2.0
				},
				"MODE_WARM_UP": {
					"name": "Mode Warm-Up",
					"type": "float",
					"unit": "s",
					"min": 0.0,
					"max": 120.0
				},
				"SCALE_CHANGE_HOLD": {
					"name": "Scale Change Hold",
					"type": "float",
					"unit": "s",
					"min": 0.0,
					"max": 60.0
				},
				"MODE_RATIO": {
					"name": "Mode Note Ratio",
					"type": "float",
					"min": 1.0,
					"max": 5.0
				}
			})");
		}

	private:
		// Divides by the sum, if there is one, and returns the sum.
		static double Normalise(std::array<double, 12>& histogram)
		{
			const double sum = std::reduce(histogram.begin(), histogram.end(), 0.0);
			if (sum > 0.0)
			{
				for (auto& value : histogram)
					value /= sum;
			}
			return sum;
		}

		KeySignature FindKeyScaleMatch(const std::array<double, 12>& histogram, const std::array<double, 12>& roots, PersistentData& data, double dt) const
		{
			std::array<double, 12> similarity{};
			FindTotalScaleSimilarity(histogram, similarity);

			double maxSimilarity = 0.0;
			int bestKey = 0;
			for (int i = 0; i < 12; i++)
			{
				if (similarity[i] > maxSimilarity)
				{
					maxSimilarity = similarity[i];
					bestKey = i;
				}
			}

			if (bestKey != data.KeyScale)
			{
				data.KeyScale = bestKey;
				data.KeyScaleSeconds = 0.0;
			}
			else
				data.KeyScaleSeconds += dt;

			int relativeMinorIndex = Scales.at(bestKey)[5]; // The 6th note in the major scale is the root of the relative minor
			const double weight = m_Settings.CHORD_ROOT_WEIGHT;
			const bool isMinor = histogram[relativeMinorIndex] + weight * roots[relativeMinorIndex] > histogram[bestKey] + weight * roots[bestKey];

			if (m_Settings.DETECT_MODES == "Yes" && data.KeyHeardSeconds >= m_Settings.MODE_WARM_UP && data.KeyScaleSeconds >= m_Settings.SCALE_CHANGE_HOLD)
				return FindModalKey(histogram, bestKey, isMinor ? AEOLIAN : IONIAN);
			return isMinor ? MakeKeySignature(relativeMinorIndex, true) : MakeKeySignature(bestKey, false);
		}

		// Another of the scale's six tonics replaces the pair's when its tonic + half its fifth + half its third leads by
		// TONIC_MARGIN, and, for a mode other than Ionian or Aeolian, when its telling note carries MODE_RATIO times the
		// plain mode's note. The key then names the scale's major or relative minor, by the mode's third.
		KeySignature FindModalKey(const std::array<double, 12>& histogram, int scale, int pairDegree) const
		{
			auto tonicOf = [scale](int degree) { return (scale + MajorSteps[degree]) % 12; };
			std::array<double, 6> scores{};
			for (int degree = 0; degree < 6; degree++)
			{
				const int tonic = tonicOf(degree);
				const int third = (scale + MajorSteps[(degree + 2) % 7]) % 12;
				scores[degree] = histogram[tonic] + 0.5 * histogram[(tonic + 7) % 12] + 0.5 * histogram[third];
			}
			const int best = (int)(std::max_element(scores.begin(), scores.end()) - scores.begin());

			const int relativeMinor = tonicOf(AEOLIAN);
			KeySignature pairKey = pairDegree == AEOLIAN ? MakeKeySignature(relativeMinor, true) : MakeKeySignature(scale, false);
			if (best == pairDegree || scores[best] <= (1.0 + m_Settings.TONIC_MARGIN) * scores[pairDegree])
				return pairKey;
			if (best == IONIAN || best == AEOLIAN)
				return best == AEOLIAN ? MakeKeySignature(relativeMinor, true) : MakeKeySignature(scale, false);

			const int tonic = tonicOf(best);
			const double telling = histogram[(tonic + TellingNotes[best][0]) % 12];
			const double plain = histogram[(tonic + TellingNotes[best][1]) % 12];
			const bool isMinor = best == 1 || best == 2;
			const bool thirdAgrees = (histogram[(tonic + 3) % 12] > histogram[(tonic + 4) % 12]) == isMinor;
			if (!thirdAgrees || telling < MIN_MODE_SHARE || telling <= m_Settings.MODE_RATIO * plain)
				return pairKey;

			KeySignature key = isMinor ? MakeKeySignature(relativeMinor, true) : MakeKeySignature(scale, false);
			key.Modal = DegreeModes[best];
			key.ModalTonic = NoteNames.at(tonic);
			key.ModalTonicClass = tonic;
			return key;
		}

		// Krumhansl-Schmuckler: the key whose profile, rotated to its tonic, correlates best with the histogram.
		KeySignature FindKeyKrumhansl(const std::array<double, 12>& histogram, const std::array<double, 12>& roots) const
		{
			const double histogramMean = std::reduce(histogram.begin(), histogram.end(), 0.0) / 12.0;
			double histogramVariance = 0.0;
			for (double value : histogram)
				histogramVariance += (value - histogramMean) * (value - histogramMean);
			// Every class equally weighted correlates with nothing, so it names no key.
			if (histogramVariance < MIN_HISTOGRAM_VARIANCE)
				return KeySignature{};

			double bestCorrelation = -std::numeric_limits<double>::infinity();
			int bestTonic = 0;
			bool bestIsMinor = false;
			for (int tonic = 0; tonic < 12; tonic++)
			{
				const double major = ProfileCorrelation(histogram, histogramMean, histogramVariance, KrumhanslMajor, tonic);
				if (major > bestCorrelation)
				{
					bestCorrelation = major;
					bestTonic = tonic;
					bestIsMinor = false;
				}

				const double minor = ProfileCorrelation(histogram, histogramMean, histogramVariance, KrumhanslMinor, tonic);
				if (minor > bestCorrelation)
				{
					bestCorrelation = minor;
					bestTonic = tonic;
					bestIsMinor = true;
				}
			}

			const int relativeTonic = bestIsMinor ? (bestTonic + 3) % 12 : (bestTonic + 9) % 12;
			const double relativeCorrelation = ProfileCorrelation(histogram, histogramMean, histogramVariance, bestIsMinor ? KrumhanslMajor : KrumhanslMinor, relativeTonic);
			const double weight = m_Settings.CHORD_ROOT_WEIGHT;
			if (relativeCorrelation + weight * roots[relativeTonic] > bestCorrelation + weight * roots[bestTonic])
				return MakeKeySignature(relativeTonic, !bestIsMinor);
			return MakeKeySignature(bestTonic, bestIsMinor);
		}

		static double ProfileCorrelation(const std::array<double, 12>& histogram, double histogramMean, double histogramVariance, const std::array<double, 12>& profile, int tonic)
		{
			const double profileMean = std::reduce(profile.begin(), profile.end(), 0.0) / 12.0;
			double covariance = 0.0;
			double profileVariance = 0.0;
			for (int i = 0; i < 12; i++)
			{
				const double profileDeviation = profile[i] - profileMean;
				covariance += (histogram[(tonic + i) % 12] - histogramMean) * profileDeviation;
				profileVariance += profileDeviation * profileDeviation;
			}
			return covariance / std::sqrt(histogramVariance * profileVariance);
		}

		KeySignature MakeKeySignature(int tonicClass, bool isMinor) const
		{
			KeySignature keySig;
			keySig.Tonic = NoteNames.at(tonicClass);
			keySig.TonicClass = tonicClass;
			keySig.ModeName = isMinor ? "Minor" : "Major";
			keySig.Name = keySig.Tonic + " " + keySig.ModeName;
			// A minor key sends its relative major's scale: the same pitch classes as its natural minor.
			keySig.Scale = Scales.at(isMinor ? (tonicClass + 3) % 12 : tonicClass);
			return keySig;
		}

		void FindTotalScaleSimilarity(const std::array<double, 12>& histogram, std::array<double, 12>& outSimilarity) const
		{
			for (int i = 0; i < 12; i++)
			{
				std::array<int, 7> scale = Scales.at(i);
				for (int j = 0; j < 7; j++)
				{
					outSimilarity[i] += histogram[scale[j]];
				}
			}
		}
	};
}
