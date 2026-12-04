#pragma once
#include "../AnalysisStage.h"
#include "../AnalysisPipeline.h"
#include "../AnalysisUtils.h"
#include <algorithm>
#include <numeric>
#include <string>

namespace Adagio
{
	struct ChordPredictorSettings
	{
		float ROLLING_WINDOW = 0.5f;
		float NOTE_COST = 0.09f;
		float BASS_BONUS = 1.0f;
		float BASS_BELOW = 160.0f;
		float CHORD_HOLD = 0.25f;

		NLOHMANN_DEFINE_TYPE_INTRUSIVE_WITH_DEFAULT(ChordPredictorSettings, ROLLING_WINDOW, NOTE_COST, BASS_BONUS, BASS_BELOW, CHORD_HOLD)
	};

	class ChordPredictor : public ConfigurableStage<ChordPredictorSettings>
	{
	private:
		static constexpr double ROOT_TIE_BREAK = 1e-3;
		static constexpr size_t MAX_TEMPLATE_CHORDS = 5;

		struct ChordTemplate
		{
			std::string Quality;
			std::vector<int> Intervals;
		};

		struct TemplateCandidate
		{
			int Root = 0;
			const ChordTemplate* Template = nullptr;
			double Score = 0.0;
		};

		const std::vector<ChordTemplate> Templates = {
			{ "", { 0, 4, 7 } },
			{ "6/9", { 0, 4, 7, 2, 9 } },
			{ "11", { 0, 4, 7, 2, 10, 5 } },
			{ "9", { 0, 4, 7, 2, 10 } },
			{ "maj13", { 0, 4, 7, 2, 11, 9 } },
			{ "maj9", { 0, 4, 7, 2, 11 } },
			{ "add9", { 0, 4, 7, 2 } },
			{ "6", { 0, 4, 7, 9 } },
			{ "7b9", { 0, 4, 7, 10, 1 } },
			{ "7#9", { 0, 4, 7, 10, 3 } },
			{ "7", { 0, 4, 7, 10 } },
			{ "maj7", { 0, 4, 7, 11 } },
			{ "m6", { 0, 3, 7, 9 } },
			{ "m9", { 0, 3, 7, 10, 2 } },
			{ "m7", { 0, 3, 7, 10 } },
			{ "mM7", { 0, 3, 7, 11 } },
			{ "m", { 0, 3, 7 } },
			{ "7sus2", { 0, 2, 7, 10 } },
			{ "sus2", { 0, 2, 7 } },
			{ "9sus4", { 0, 5, 7, 10, 2 } },
			{ "7sus4", { 0, 5, 7, 10 } },
			{ "sus4", { 0, 5, 7 } },
			{ "dim7", { 0, 3, 6, 9 } },
			{ "m7b5", { 0, 3, 6, 10 } },
			{ "dim", { 0, 3, 6 } },
			{ "aug", { 0, 4, 8 } },
			{ "5", { 0, 7 } }
		};

	public:
		static constexpr std::string_view Name = "ChordPredictor";
		std::string_view GetStageName() const override { return Name; }

		virtual void Execute(AnalysisContext* context) override
		{
			const float rollingWindowTime = m_Settings.ROLLING_WINDOW;
			const double timestamp = context->Frame.Timestamp;

			auto& frames = context->PersistentData->ChordFrames;
			frames.push_back({ timestamp, context->Frame.DeltaTime, context->Notes });
			while (!frames.empty() && std::abs(timestamp - frames.front().Timestamp) > rollingWindowTime)
				frames.pop_front();

			std::map<int, float> frequencyHistogram;
			std::array<double, 12> notesHistogram = { 0.0 };
			std::array<double, 12> bassHistogram = { 0.0 };
			std::array<double, 12> presenceSeconds = { 0.0 };
			std::map<int, std::vector<Note>> noteClasses;
			for (const auto& frame : frames)
			{
				std::array<bool, 12> sounded = { false };
				for (const auto& note : frame.Notes)
				{
					const double weight = note.PeakInfo.Score * frame.DeltaTime;
					frequencyHistogram[(int)std::round(note.PeakInfo.Frequency)] += weight;

					const int noteClass = note.Midi % 12;
					notesHistogram[noteClass] += weight;
					if (note.PeakInfo.Frequency < m_Settings.BASS_BELOW)
						bassHistogram[noteClass] += weight;
					noteClasses[noteClass].push_back(note);
					sounded[noteClass] = true;
				}
				for (int i = 0; i < 12; i++)
				{
					if (sounded[i])
						presenceSeconds[i] += frame.DeltaTime;
				}
			}

			if (noteClasses.empty())
			{
				context->PersistentData->LastChordRoot = -1;
				return;
			}

			double sum = std::reduce(notesHistogram.begin(), notesHistogram.end(), 0.0);
			if (sum > 0)
			{
				for (auto& val : notesHistogram)
					val /= sum;
			}

			for (int i = 0; i < notesHistogram.size(); i++)
			{
				std::sort(noteClasses[i].begin(), noteClasses[i].end(), [](const Note& a, const Note& b)
				{
					return a.PeakInfo.Score > b.PeakInfo.Score;
				});
			}

			std::vector<Chord> possibleChords = MatchTemplates(notesHistogram, bassHistogram, presenceSeconds, noteClasses, context->PersistentData->PreviousChord);

			context->PersistentData->PreviousChord = possibleChords.empty() ? Chord() : possibleChords[0];
			context->PersistentData->LastChordRoot = context->PersistentData->PreviousChord.RootClass;
			context->ChordFrequencyHistogram = std::move(frequencyHistogram);
			context->PredictedChords = std::move(possibleChords);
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
					"min": 0.01,
					"max": 5.0
				},
				"NOTE_COST": {
					"name": "Note Cost",
					"type": "float",
					"min": 0.0,
					"max": 0.5
				},
				"BASS_BONUS": {
					"name": "Bass Bonus",
					"type": "float",
					"min": 0.0,
					"max": 5.0
				},
				"BASS_BELOW": {
					"name": "Bass Below",
					"type": "float",
					"unit": "Hz",
					"min": 50.0,
					"max": 500.0
				},
				"CHORD_HOLD": {
					"name": "Chord Hold",
					"type": "float",
					"min": 0.0,
					"max": 2.0
				}
			})");
		}

	private:
		std::vector<Chord> MatchTemplates(const std::array<double, 12>& notesHistogram, const std::array<double, 12>& bassHistogram, const std::array<double, 12>& presenceSeconds, const std::map<int, std::vector<Note>>& noteClasses, const Chord& previousChord) const
		{
			if (std::reduce(notesHistogram.begin(), notesHistogram.end(), 0.0) <= 0.0)
				return {};

			const double cost = m_Settings.NOTE_COST;
			const double bassMax = *std::max_element(bassHistogram.begin(), bassHistogram.end());
			std::vector<TemplateCandidate> candidates;
			candidates.reserve(12 * Templates.size());
			for (int root = 0; root < 12; root++)
			{
				for (const ChordTemplate& chordTemplate : Templates)
				{
					double score = ROOT_TIE_BREAK * notesHistogram[root];
					for (int interval : chordTemplate.Intervals)
						score += notesHistogram[(root + interval) % 12] - cost;
					if (bassMax > 0.0)
						score += m_Settings.BASS_BONUS * cost * bassHistogram[root] / bassMax;
					if (previousChord.Root == NoteNames.at(root) && previousChord.Quality == chordTemplate.Quality)
						score += m_Settings.CHORD_HOLD * cost;
					candidates.push_back({ root, &chordTemplate, score });
				}
			}
			std::stable_sort(candidates.begin(), candidates.end(), [](const TemplateCandidate& a, const TemplateCandidate& b)
			{
				return a.Score > b.Score;
			});
			candidates.resize(std::min(candidates.size(), MAX_TEMPLATE_CHORDS));

			const double best = candidates.front().Score;
			const double range = best - candidates.back().Score;
			double weightSum = 0.0;
			std::vector<Chord> chords;
			for (const TemplateCandidate& candidate : candidates)
			{
				Chord chord;
				chord.Root = NoteNames.at(candidate.Root);
				chord.RootClass = candidate.Root;
				chord.Quality = candidate.Template->Quality;
				chord.Name = chord.Root + chord.Quality;
				for (int interval : candidate.Template->Intervals)
				{
					const auto notes = noteClasses.find((candidate.Root + interval) % 12);
					if (notes != noteClasses.end() && !notes->second.empty())
						chord.Notes.push_back(notes->second[0]);
				}
				chord.RootPresenceSeconds = presenceSeconds[candidate.Root];
				chord.NumExtentions = std::max((int)candidate.Template->Intervals.size() - 3, 0);
				chord.Probability = 1.0 + (range > 1e-6 ? 1.0 - (best - candidate.Score) / range : 0.0);
				weightSum += chord.Probability;
				chords.push_back(std::move(chord));
			}
			for (Chord& chord : chords)
				chord.Probability /= weightSum;
			return chords;
		}
	};
}
