// ChordPredictor chooses by template: each quality in its table, on each root, scores its classes' share of the window's
// histogram less NOTE_COST apiece, plus BASS_BONUS x NOTE_COST for a root that is the window's strongest class below
// BASS_BELOW and CHORD_HOLD x NOTE_COST for the chord named last frame. The frames here are 0.1 s apart.
#include "../src/Analysis/AnalysisPipeline.h"
#include "../src/Analysis/AudioFrame.h"
#include "../src/Analysis/Stages/ChordPredictor.h"

#include <doctest/doctest.h>

#include <cmath>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

namespace
{
	constexpr double HOP_SECONDS = 0.1;
	constexpr int A2 = 45;
	constexpr int C3 = 48;
	constexpr int A3 = 57;
	constexpr int C4 = 60;
	constexpr int E4 = 64;
	constexpr int G4 = 67;
	constexpr int A4 = 69;
	constexpr int DFLAT5 = 73;

	Adagio::Note MakeNote(int midi, float score = 1.0f)
	{
		const float hz = 440.0f * std::pow(2.0f, (midi - 69) / 12.0f);
		return { "", midi, { hz, score, score }, 0.0f, 0.0 };
	}

	nlohmann::json TemplateSettings(float bassBonus = 1.0f, float chordHold = 0.25f)
	{
		nlohmann::json settings = nlohmann::json::object();
		settings["BASS_BONUS"] = bassBonus;
		settings["CHORD_HOLD"] = chordHold;
		return settings;
	}

	// One ChordPredictor fed frame after frame, as the pipeline would.
	class ChordRun
	{
	public:
		explicit ChordRun(const nlohmann::json& settings)
		{
			m_Predictor.ApplySettings(settings);
			m_Frame.SampleRate = 8000;
			m_Frame.FrameLength = 8192;
			m_Frame.DeltaTime = HOP_SECONDS;
		}

		std::vector<Adagio::Chord> Step(const std::vector<Adagio::Note>& notes, double advance = HOP_SECONDS)
		{
			m_Frame.Timestamp += advance;
			Adagio::AnalysisContext context{ m_Frame, &m_Persistent };
			context.Notes = notes;
			m_Predictor.Execute(&context);
			return context.PredictedChords;
		}

		const Adagio::PersistentData& Persistent() const { return m_Persistent; }

	private:
		Adagio::ChordPredictor m_Predictor;
		Adagio::AudioFrame m_Frame;
		Adagio::PersistentData m_Persistent;
	};

	std::string TopChord(const std::vector<Adagio::Chord>& chords)
	{
		return chords.empty() ? std::string() : chords[0].Name;
	}
}

TEST_CASE("a class too weak to pay its cost is left out of the chord")
{
	const std::vector<Adagio::Note> notes = { MakeNote(C4), MakeNote(E4), MakeNote(G4), MakeNote(DFLAT5, 0.4f) };

	ChordRun templates(TemplateSettings());
	CHECK(TopChord(templates.Step(notes)) == "C");
}

TEST_CASE("each shape in the table is named when its notes sound over its root")
{
	// The root sounds in the bass (C3, under BASS_BELOW), the rest an octave up, all at the same strength. Several of
	// these share their classes with another root's chord (C6 and Am7, Csus2 and Gsus4), which the bass decides.
	const std::vector<std::pair<std::vector<int>, std::string>> shapes = {
		{ { 7 }, "C5" },
		{ { 4, 7 }, "C" },
		{ { 3, 7 }, "Cm" },
		{ { 3, 6 }, "Cdim" },
		{ { 4, 8 }, "Caug" },
		{ { 4, 7, 10 }, "C7" },
		{ { 4, 7, 11 }, "Cmaj7" },
		{ { 3, 7, 10 }, "Cm7" },
		{ { 3, 6, 10 }, "Cm7b5" },
		{ { 2, 7 }, "Csus2" },
		{ { 5, 7 }, "Csus4" },
		{ { 2, 7, 10 }, "C7sus2" },
		{ { 5, 7, 10 }, "C7sus4" },
		{ { 2, 5, 7, 10 }, "C9sus4" },
		{ { 4, 7, 9 }, "C6" },
		{ { 4, 7, 10, 2 }, "C9" },
	};

	for (const auto& [intervals, name] : shapes)
	{
		CAPTURE(name);
		std::vector<Adagio::Note> notes = { MakeNote(C3) };
		for (int interval : intervals)
			notes.push_back(MakeNote(C4 + interval));
		ChordRun run(TemplateSettings());
		CHECK(TopChord(run.Step(notes)) == name);
	}
}

TEST_CASE("the bass note decides between two readings of the same classes")
{
	SUBCASE("A in the bass is Am7")
	{
		ChordRun run(TemplateSettings());
		CHECK(TopChord(run.Step({ MakeNote(A2), MakeNote(C4), MakeNote(E4), MakeNote(G4) })) == "Am7");
	}
	SUBCASE("C in the bass is C6")
	{
		ChordRun run(TemplateSettings());
		CHECK(TopChord(run.Step({ MakeNote(C3), MakeNote(A3), MakeNote(E4), MakeNote(G4) })) == "C6");
	}
	SUBCASE("without the prior, the tie goes to the first root in the table")
	{
		ChordRun run(TemplateSettings(0.0f));
		CHECK(TopChord(run.Step({ MakeNote(A2), MakeNote(C4), MakeNote(E4), MakeNote(G4) })) == "C6");
	}
}

TEST_CASE("the chord named last frame wins a tie")
{
	const std::vector<Adagio::Note> ambiguous = { MakeNote(C4), MakeNote(E4), MakeNote(G4), MakeNote(A4) };

	SUBCASE("held")
	{
		ChordRun run(TemplateSettings());
		REQUIRE(TopChord(run.Step({ MakeNote(A2), MakeNote(C4), MakeNote(E4), MakeNote(G4) })) == "Am7");
		// A second on, the window holds only the new frame, which has no bass to choose by.
		CHECK(TopChord(run.Step(ambiguous, 1.0)) == "Am7");
	}
	SUBCASE("not held")
	{
		ChordRun run(TemplateSettings(1.0f, 0.0f));
		REQUIRE(TopChord(run.Step({ MakeNote(A2), MakeNote(C4), MakeNote(E4), MakeNote(G4) })) == "Am7");
		CHECK(TopChord(run.Step(ambiguous, 1.0)) == "C6");
	}
}

TEST_CASE("the root named last frame is left for the key, and none once the window holds no notes")
{
	ChordRun run(TemplateSettings());
	const std::vector<Adagio::Chord> chords = run.Step({ MakeNote(A2), MakeNote(C4), MakeNote(E4), MakeNote(G4) });
	REQUIRE(TopChord(chords) == "Am7");
	CHECK(chords[0].RootClass == 9);
	CHECK(run.Persistent().LastChordRoot == 9);

	// A second on, the window has emptied: no chord is named, though the last one is kept for CHORD_HOLD.
	CHECK(run.Step({}, 1.0).empty());
	CHECK(run.Persistent().LastChordRoot == -1);
	CHECK(run.Persistent().PreviousChord.Name == "Am7");
}

TEST_CASE("template chords come best first, with probabilities that sum to 1")
{
	ChordRun run(TemplateSettings());
	const std::vector<Adagio::Chord> chords = run.Step({ MakeNote(A2), MakeNote(C4), MakeNote(E4), MakeNote(G4) });
	REQUIRE(chords.size() == 5);
	for (size_t i = 1; i < chords.size(); i++)
		CHECK(chords[i - 1].Probability >= chords[i].Probability);
	const double sum = std::accumulate(chords.begin(), chords.end(), 0.0, [](double total, const Adagio::Chord& chord) { return total + chord.Probability; });
	CHECK(sum == doctest::Approx(1.0));
	CHECK(chords[0].Root == "A");
	CHECK(chords[0].Quality == "m7");
	CHECK(chords[0].Notes.size() == 4);
	CHECK(chords[0].Notes[0].Midi == A2);
}
