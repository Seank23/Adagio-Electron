// KeyGate: a note outside the detected key and its ADJACENT_KEYS neighbours on the circle of fifths is held back until it
// has sounded for OUT_OF_KEY_HOLD without a break; every other note passes at once. The frames here are 0.1 s apart.
#include "../src/Analysis/AnalysisPipeline.h"
#include "../src/Analysis/AudioFrame.h"
#include "../src/Analysis/Stages/KeyDetector.h"
#include "../src/Analysis/Stages/KeyGate.h"

#include <doctest/doctest.h>

#include <cmath>
#include <set>
#include <vector>

namespace
{
	constexpr double HOP_SECONDS = 0.1;
	constexpr int C4 = 60;
	constexpr int CSHARP4 = 61;
	constexpr int EFLAT4 = 63;
	constexpr int E4 = 64;
	constexpr int FSHARP4 = 66;
	constexpr int GSHARP4 = 68;
	constexpr int A4 = 69;
	constexpr int BFLAT4 = 70;

	const Adagio::KeySignature C_MAJOR{ "C Major", "C", 0, "Major", { 0, 2, 4, 5, 7, 9, 11 } };

	Adagio::Note MakeNote(int midi)
	{
		const float hz = 440.0f * std::pow(2.0f, (midi - 69) / 12.0f);
		return { "", midi, { hz, 1.0f, 1.0f }, 0.0f, 0.0 };
	}

	// One KeyGate fed frame after frame, as the pipeline would.
	class GateRun
	{
	public:
		GateRun(float hold, int adjacentKeys)
		{
			m_Gate.ApplySettings({ {"OUT_OF_KEY_HOLD", hold}, {"ADJACENT_KEYS", adjacentKeys} });
			m_Frame.SampleRate = 8000;
			m_Frame.FrameLength = 8192;
			m_Frame.DeltaTime = HOP_SECONDS;
		}

		std::set<int> Step(const std::vector<int>& midis, const Adagio::KeySignature& key = C_MAJOR, double advance = HOP_SECONDS)
		{
			m_Frame.Timestamp += advance;
			Adagio::AnalysisContext context{ m_Frame, &m_Persistent };
			for (int midi : midis)
				context.Notes.push_back(MakeNote(midi));
			context.PredictedKey = key;
			m_Gate.Execute(&context);

			std::set<int> passed;
			for (const Adagio::Note& note : context.Notes)
				passed.insert(note.Midi);
			return passed;
		}

	private:
		Adagio::KeyGate m_Gate;
		Adagio::AudioFrame m_Frame;
		Adagio::PersistentData m_Persistent;
	};

	std::set<int> AllowedOf(const Adagio::KeySignature& key, int adjacentKeys)
	{
		const std::array<bool, 12> allowed = Adagio::KeyGate::AllowedClasses(key.Scale, adjacentKeys);
		std::set<int> classes;
		for (int i = 0; i < 12; i++)
		{
			if (allowed[i])
				classes.insert(i);
		}
		return classes;
	}
}

TEST_CASE("the allowed pitch classes are the key's scale and its neighbours' on the circle of fifths")
{
	CHECK(AllowedOf(C_MAJOR, 0) == std::set<int>{ 0, 2, 4, 5, 7, 9, 11 });
	// G major brings F#, F major Bb.
	CHECK(AllowedOf(C_MAJOR, 1) == std::set<int>{ 0, 2, 4, 5, 6, 7, 9, 10, 11 });
	// D major brings C#, Bb major Eb.
	CHECK(AllowedOf(C_MAJOR, 2) == std::set<int>{ 0, 1, 2, 3, 4, 5, 6, 7, 9, 10, 11 });
	// A major and Eb major both bring G#/Ab, the last class.
	CHECK(AllowedOf(C_MAJOR, 3).size() == 12);
}

TEST_CASE("with no key detected, every note passes")
{
	GateRun run(0.3f, 0);
	CHECK(run.Step({ C4, CSHARP4, EFLAT4 }, Adagio::KeySignature{}) == std::set<int>{ C4, CSHARP4, EFLAT4 });
}

TEST_CASE("an in-key note passes at once, and an out-of-key one once it has sounded for the hold")
{
	GateRun run(0.3f, 0);
	CHECK(run.Step({ E4, CSHARP4 }) == std::set<int>{ E4 });
	CHECK(run.Step({ E4, CSHARP4 }) == std::set<int>{ E4 });
	CHECK(run.Step({ E4, CSHARP4 }) == std::set<int>{ E4, CSHARP4 });
	CHECK(run.Step({ E4, CSHARP4 }) == std::set<int>{ E4, CSHARP4 });
}

TEST_CASE("a note from an adjacent key passes at once")
{
	SUBCASE("none allowed")
	{
		GateRun run(0.3f, 0);
		CHECK(run.Step({ C4, FSHARP4, BFLAT4, EFLAT4 }) == std::set<int>{ C4 });
	}
	SUBCASE("one either side: G major's F# and F major's Bb")
	{
		GateRun run(0.3f, 1);
		CHECK(run.Step({ C4, FSHARP4, BFLAT4, EFLAT4, CSHARP4 }) == std::set<int>{ C4, FSHARP4, BFLAT4 });
	}
	SUBCASE("two either side: D major's C# and Bb major's Eb, but not G#")
	{
		GateRun run(0.3f, 2);
		CHECK(run.Step({ C4, CSHARP4, EFLAT4, GSHARP4 }) == std::set<int>{ C4, CSHARP4, EFLAT4 });
	}
	SUBCASE("three either side lets every class through")
	{
		GateRun run(0.3f, 3);
		CHECK(run.Step({ GSHARP4 }) == std::set<int>{ GSHARP4 });
	}
}

TEST_CASE("a hold of 0 lets every note through")
{
	GateRun run(0.0f, 0);
	CHECK(run.Step({ CSHARP4, EFLAT4 }) == std::set<int>{ CSHARP4, EFLAT4 });
}

TEST_CASE("a note that stops for a frame starts its hold again")
{
	GateRun run(0.3f, 0);
	run.Step({ CSHARP4 });
	run.Step({ CSHARP4 });
	run.Step({});
	CHECK(run.Step({ CSHARP4 }).empty());
	CHECK(run.Step({ CSHARP4 }).empty());
	CHECK(run.Step({ CSHARP4 }) == std::set<int>{ CSHARP4 });
}

TEST_CASE("a seek starts every hold again")
{
	GateRun run(0.3f, 0);
	run.Step({ CSHARP4 });
	run.Step({ CSHARP4 });
	CHECK(run.Step({ CSHARP4 }) == std::set<int>{ CSHARP4 });
	CHECK(run.Step({ CSHARP4 }, C_MAJOR, 5.0).empty());
}

TEST_CASE("a note held back still counts towards the key, and a minor key uses its relative major's neighbours")
{
	Adagio::AudioFrame frame;
	frame.SampleRate = 8000;
	frame.FrameLength = 8192;
	frame.Timestamp = 1.0;
	frame.DeltaTime = HOP_SECONDS;
	Adagio::PersistentData persistent;
	Adagio::AnalysisContext context{ frame, &persistent };
	for (int midi : { A4, A4 - 12, C4, E4, EFLAT4, FSHARP4, BFLAT4 })
		context.Notes.push_back(MakeNote(midi));
	context.Notes[0].PeakInfo.Score = 8.0f;
	context.Notes[1].PeakInfo.Score = 8.0f;
	context.Notes[2].PeakInfo.Score = 4.0f;
	context.Notes[3].PeakInfo.Score = 4.0f;

	Adagio::KeyDetector detector;
	detector.Execute(&context);
	REQUIRE(context.PredictedKey.Name == "A Minor");

	Adagio::KeyGate gate;
	gate.ApplySettings({ {"OUT_OF_KEY_HOLD", 0.3f}, {"ADJACENT_KEYS", 1} });
	gate.Execute(&context);

	std::set<int> passed;
	for (const Adagio::Note& note : context.Notes)
		passed.insert(note.Midi);
	// E minor's F# and D minor's Bb pass; Eb is in neither.
	CHECK(passed == std::set<int>{ A4 - 12, C4, E4, FSHARP4, A4, BFLAT4 });
	CHECK(persistent.NoteClassAccumulator[3] > 0.0);
}
