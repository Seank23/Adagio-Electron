// KeyDetector's chord roots: the roots ChordPredictor names, counted in source seconds and decayed like the notes, join
// each algorithm's choice between the key it found and that key's relative, weighted by CHORD_ROOT_WEIGHT.
// The frames here are 0.1 s apart.
#include "../src/Analysis/AnalysisPipeline.h"
#include "../src/Analysis/AudioFrame.h"
#include "../src/Analysis/Stages/KeyDetector.h"

#include <doctest/doctest.h>

#include <cmath>
#include <map>
#include <string>

namespace
{
	constexpr double HOP_SECONDS = 0.1;
	constexpr int C = 0;
	constexpr int G = 7;
	constexpr int A = 9;
	constexpr int NO_CHORD = -1;

	// The C major scale with A a little louder than C: Scale Match names A Minor.
	const std::map<int, float> A_OVER_C = { { 0, 4.0f }, { 2, 3.0f }, { 4, 3.0f }, { 5, 3.0f }, { 7, 3.0f }, { 9, 5.0f }, { 11, 3.0f } };
	// The same scale weighted like A minor's profile: Krumhansl names A Minor, correlating 0.95 against C Major's 0.59.
	const std::map<int, float> A_MINOR_SHAPE = { { 0, 5.0f }, { 2, 2.0f }, { 4, 6.0f }, { 5, 2.0f }, { 7, 3.0f }, { 9, 10.0f }, { 11, 2.0f } };

	Adagio::Note MakeNote(int midi, float score)
	{
		const float hz = 440.0f * std::pow(2.0f, (midi - 69) / 12.0f);
		return { "", midi, { hz, score, score }, 0.0f, 0.0 };
	}

	// One KeyDetector fed frame after frame, as the pipeline would.
	class KeyRun
	{
	public:
		KeyRun(const std::string& algorithm, float chordRootWeight)
		{
			m_Detector.ApplySettings({ {"ALGORITHM", algorithm}, {"CHORD_ROOT_WEIGHT", chordRootWeight} });
			m_Frame.SampleRate = 8000;
			m_Frame.FrameLength = 8192;
			m_Frame.DeltaTime = HOP_SECONDS;
		}

		// One frame of notes, weighted by pitch class, after ChordPredictor named chordRoot in the frame before.
		std::string Step(const std::map<int, float>& weights, int chordRoot)
		{
			m_Frame.Timestamp += HOP_SECONDS;
			m_Persistent.LastChordRoot = chordRoot;
			Adagio::AnalysisContext context{ m_Frame, &m_Persistent };
			for (const auto& [pitchClass, weight] : weights)
				context.Notes.push_back(MakeNote(60 + pitchClass, weight));
			m_Detector.Execute(&context);
			return context.PredictedKey.Name;
		}

		const Adagio::PersistentData& Persistent() const { return m_Persistent; }

	private:
		Adagio::KeyDetector m_Detector;
		Adagio::AudioFrame m_Frame;
		Adagio::PersistentData m_Persistent;
	};
}

TEST_CASE("Scale Match: chord roots decide between the major key and its relative minor")
{
	SUBCASE("with no chord, the louder tonic decides")
	{
		KeyRun run("Scale Match", 1.0f);
		CHECK(run.Step(A_OVER_C, NO_CHORD) == "A Minor");
	}
	SUBCASE("C chords make it C Major")
	{
		KeyRun run("Scale Match", 1.0f);
		CHECK(run.Step(A_OVER_C, C) == "C Major");
	}
	SUBCASE("at weight 0 the roots count for nothing")
	{
		KeyRun run("Scale Match", 0.0f);
		CHECK(run.Step(A_OVER_C, C) == "A Minor");
	}
	SUBCASE("a root that is neither tonic leaves the choice to the notes")
	{
		KeyRun run("Scale Match", 1.0f);
		CHECK(run.Step(A_OVER_C, G) == "A Minor");
	}
}

TEST_CASE("Krumhansl: chord roots decide between the key it finds and its relative")
{
	SUBCASE("with no chord, the profile decides")
	{
		KeyRun run("Krumhansl", 1.0f);
		CHECK(run.Step(A_MINOR_SHAPE, NO_CHORD) == "A Minor");
	}
	SUBCASE("C chords make it C Major")
	{
		KeyRun run("Krumhansl", 1.0f);
		CHECK(run.Step(A_MINOR_SHAPE, C) == "C Major");
	}
	SUBCASE("at weight 0 the roots count for nothing")
	{
		KeyRun run("Krumhansl", 0.0f);
		CHECK(run.Step(A_MINOR_SHAPE, C) == "A Minor");
	}
	SUBCASE("A chords keep it A Minor")
	{
		KeyRun run("Krumhansl", 1.0f);
		CHECK(run.Step(A_MINOR_SHAPE, A) == "A Minor");
	}
}

TEST_CASE("chord roots count in source seconds and decay with the key, and a frame with no chord adds none")
{
	KeyRun run("Scale Match", 1.0f);
	run.Step(A_OVER_C, C);
	CHECK(run.Persistent().ChordRootAccumulator[C] == doctest::Approx(HOP_SECONDS));

	run.Step(A_OVER_C, NO_CHORD);
	const double decay = std::exp(-HOP_SECONDS / (Adagio::KeyDetectorSettings{}.ROLLING_WINDOW / 3.0));
	CHECK(run.Persistent().ChordRootAccumulator[C] == doctest::Approx(HOP_SECONDS * decay));
	for (int pitchClass = 1; pitchClass < 12; pitchClass++)
		CHECK(run.Persistent().ChordRootAccumulator[pitchClass] == 0.0);
}
