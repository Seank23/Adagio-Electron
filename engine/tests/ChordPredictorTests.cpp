// ChordPredictor's Templates algorithm: each quality GetChordQuality names, on each root, scores its classes' share of
// the window's histogram less NOTE_COST apiece, plus BASS_PRIOR x NOTE_COST for a root that is the window's strongest
// class below BASS_BELOW and CHORD_HOLD x NOTE_COST for the chord named last frame. The frames here are 0.1 s apart.
#include "../src/Analysis/AnalysisPipeline.h"
#include "../src/Analysis/AudioFrame.h"
#include "../src/Analysis/PipelineStore.h"
#include "../src/Analysis/Stages/ChordPredictor.h"

#include <doctest/doctest.h>

#include <cmath>
#include <filesystem>
#include <numeric>
#include <string>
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

	nlohmann::json TemplateSettings(float bassPrior = 1.0f, float chordHold = 0.25f)
	{
		nlohmann::json settings = nlohmann::json::object();
		settings["ALGORITHM"] = "Templates";
		settings["BASS_PRIOR"] = bassPrior;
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

TEST_CASE("Rotations is the stage's algorithm, and constantQ chooses by template")
{
	CHECK(Adagio::ChordPredictorSettings{}.ALGORITHM == "Rotations");

	Adagio::PipelineStore store(std::filesystem::path{});
	store.Load();
	for (const char* id : { "hps", "partialTracking", "constantQ" })
	{
		CAPTURE(id);
		const Adagio::PipelineDefinition* definition = store.Find(id);
		REQUIRE(definition != nullptr);
		for (const Adagio::StageEntry& stage : definition->Stages)
		{
			if (stage.StageID == Adagio::ChordPredictor::Name)
				CHECK(stage.Defaults.value("ALGORITHM", std::string("Rotations")) == (std::string(id) == "constantQ" ? "Templates" : "Rotations"));
		}
	}
}

TEST_CASE("a class too weak to pay its cost is left out, where Rotations makes it an extension")
{
	const std::vector<Adagio::Note> notes = { MakeNote(C4), MakeNote(E4), MakeNote(G4), MakeNote(DFLAT5, 0.4f) };

	ChordRun rotations(nlohmann::json::object());
	CHECK(TopChord(rotations.Step(notes)) == "C (b9)");

	ChordRun templates(TemplateSettings());
	CHECK(TopChord(templates.Step(notes)) == "C");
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
