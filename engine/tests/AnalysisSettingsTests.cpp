// The analysis settings channel: the schema a client generates its form from, and
// the validation a value is put through before it can reach a stage.
//
// Every rule here comes from the stage's own GetSettings(), so a new stage is
// covered the moment it is registered.
#include "../src/Analysis/AnalysisPipeline.h"
#include "../src/Analysis/AnalysisService.h"
#include "../src/Analysis/PipelineStore.h"
#include "../src/Analysis/Stages/FFTProcessor.h"
#include "../src/Analysis/Stages/NoteDetector.h"
#include "../src/Analysis/Stages/PeakExtractor.h"

#include <doctest/doctest.h>

#include <cmath>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace
{
	constexpr float Pi = 3.14159265358979323846f;

	Adagio::AudioFrame MakeToneFrame(float fundamentalHz, uint32_t sampleRate, uint32_t frameLength)
	{
		Adagio::AudioFrame frame;
		frame.SampleRate = sampleRate;
		frame.FrameLength = frameLength;
		frame.Timestamp = 1.0;
		frame.Samples.resize(frameLength);
		for (uint32_t i = 0; i < frameLength; ++i)
		{
			float sample = 0.0f;
			for (int harmonic = 1; harmonic <= 4; ++harmonic)
			{
				const float hz = fundamentalHz * static_cast<float>(harmonic);
				sample += std::sin(2.0f * Pi * hz * static_cast<float>(i) / static_cast<float>(sampleRate)) / static_cast<float>(harmonic);
			}
			frame.Samples[i] = sample;
		}
		return frame;
	}

	std::unique_ptr<Adagio::AnalysisPipeline> MakePipeline()
	{
		auto pipeline = std::make_unique<Adagio::AnalysisPipeline>();
		pipeline->AddStage(std::make_unique<Adagio::FFTProcessor>());
		pipeline->AddStage(std::make_unique<Adagio::PeakExtractor>());
		pipeline->AddStage(std::make_unique<Adagio::NoteDetector>());
		return pipeline;
	}

	// By value, not by pointer: the schema is usually a temporary at the call site, and
	// a pointer into it would dangle the moment the statement ended.
	nlohmann::json FindSetting(const nlohmann::json& schema, const std::string& stage, const std::string& key)
	{
		for (const auto& stageJson : schema.at("stages"))
		{
			if (stageJson.at("name") != stage)
				continue;
			for (const auto& setting : stageJson.at("settings"))
			{
				if (setting.at("key") == key)
					return setting;
			}
		}
		return {};
	}

	std::vector<std::string> BuiltInStageNames(const std::string& id)
	{
		Adagio::PipelineStore store(std::filesystem::path{});
		store.Load();
		const Adagio::PipelineDefinition* definition = store.Find(id);
		REQUIRE(definition != nullptr);

		std::vector<std::string> warnings;
		const nlohmann::json schema = Adagio::AnalysisService::BuildPipeline(*definition, warnings)->GetSchemaJson();
		CHECK(warnings.empty());

		std::vector<std::string> names;
		for (const auto& stage : schema.at("stages"))
			names.push_back(stage.at("name").get<std::string>());
		return names;
	}
}

TEST_CASE("The schema names every stage in pipeline order, with the value in force")
{
	const nlohmann::json schema = MakePipeline()->GetSchemaJson();

	REQUIRE(schema.at("stages").size() == 3);
	CHECK(schema.at("stages")[0].at("name") == "FFTProcessor");
	CHECK(schema.at("stages")[1].at("name") == "PeakExtractor");
	CHECK(schema.at("stages")[2].at("name") == "NoteDetector");

	const nlohmann::json window = FindSetting(schema, "FFTProcessor", "WINDOW");
	REQUIRE_FALSE(window.is_null());
	CHECK(window.at("type") == "enum");
	// The default is what the stage declares, and the value is what it is running with.
	CHECK(window.at("default") == "Hamming");
	CHECK(window.at("value") == "Hamming");
	CHECK(window.at("options").size() == 4);
}

TEST_CASE("A number carries its unit in the schema, and a count or a choice carries none")
{
	const nlohmann::json schema = MakePipeline()->GetSchemaJson();

	CHECK(FindSetting(schema, "NoteDetector", "A440_TUNING").at("unit") == "Hz");
	CHECK(FindSetting(schema, "NoteDetector", "TUNING_WINDOW").at("unit") == "s");
	CHECK(FindSetting(schema, "PeakExtractor", "MIN_SEMITONE_DISTANCE").at("unit") == "st");
	CHECK(FindSetting(schema, "PeakExtractor", "MIN_SNR_DB").at("unit") == "dB");
	// The schema spells the cents sign as a JSON escape, since MSVC reads the source without /utf-8; it parses to UTF-8.
	CHECK(FindSetting(schema, "NoteDetector", "ERROR_THRESHOLD").at("unit") == "\xC2\xA2");

	CHECK_FALSE(FindSetting(schema, "PeakExtractor", "MAX_PEAKS").contains("unit"));
	CHECK_FALSE(FindSetting(schema, "FFTProcessor", "WINDOW").contains("unit"));
}

TEST_CASE("A setting is checked against the stage's own schema")
{
	std::unique_ptr<Adagio::AnalysisPipeline> pipeline = MakePipeline();
	std::string error;

	CHECK_FALSE(pipeline->SetSetting("NoSuchStage", "WINDOW", "Hann", error));
	CHECK(error.find("NoSuchStage") != std::string::npos);

	CHECK_FALSE(pipeline->SetSetting("FFTProcessor", "NO_SUCH_KEY", 1, error));
	CHECK(error.find("NO_SUCH_KEY") != std::string::npos);

	// An enum takes one of its own options and nothing else.
	CHECK_FALSE(pipeline->SetSetting("FFTProcessor", "WINDOW", "Gaussian", error));
	CHECK_FALSE(pipeline->SetSetting("FFTProcessor", "WINDOW", 3, error));
	CHECK(pipeline->SetSetting("FFTProcessor", "WINDOW", "Hann", error));

	// MAX_PEAKS is declared an int, so 4.5 is not a value it can hold.
	CHECK_FALSE(pipeline->SetSetting("PeakExtractor", "MAX_PEAKS", 4.5, error));
	CHECK(pipeline->SetSetting("PeakExtractor", "MAX_PEAKS", 4, error));
	CHECK(pipeline->SetSetting("PeakExtractor", "MIN_SNR_DB", 1.5, error));
}

TEST_CASE("A changed setting reaches the stage on the next frame")
{
	const Adagio::AudioFrame frame = MakeToneFrame(440.0f, 8000, 4096);
	std::unique_ptr<Adagio::AnalysisPipeline> pipeline = MakePipeline();
	std::string error;

	const size_t defaultPeaks = pipeline->ProcessFrame(frame)->Context->Peaks.size();
	REQUIRE(defaultPeaks > 1);

	REQUIRE(pipeline->SetSetting("PeakExtractor", "MAX_PEAKS", 1, error));
	CHECK(pipeline->ProcessFrame(frame)->Context->Peaks.size() == 1);

	// And the schema reports what it is running with, not what it shipped with.
	const nlohmann::json maxPeaks = FindSetting(pipeline->GetSchemaJson(), "PeakExtractor", "MAX_PEAKS");
	REQUIRE_FALSE(maxPeaks.is_null());
	CHECK(maxPeaks.at("value") == 1);
	CHECK(maxPeaks.at("default") != 1);
}

TEST_CASE("The A4 reference is range-checked and names notes against itself")
{
	std::unique_ptr<Adagio::AnalysisPipeline> pipeline = MakePipeline();
	std::string error;

	// The schema reports the default before anything is set: the field is in the
	// settings macro under the schema's own key.
	const nlohmann::json tuning = FindSetting(pipeline->GetSchemaJson(), "NoteDetector", "A440_TUNING");
	REQUIRE_FALSE(tuning.is_null());
	CHECK(tuning.at("value") == doctest::Approx(440.0));

	CHECK_FALSE(pipeline->SetSetting("NoteDetector", "A440_TUNING", 400.0, error));
	CHECK(error.find("A440_TUNING") != std::string::npos);
	CHECK(pipeline->SetSetting("NoteDetector", "A440_TUNING", 442.0, error));

	// 452.9 Hz is about 50 cents sharp of A4 at 440, past the error threshold, so it
	// names nothing. Named against 452.9, it is A4 to within a few cents.
	// Each result is held, not iterated straight off ProcessFrame: the loop would bind
	// to a member of a temporary that is gone before the body runs.
	const Adagio::AudioFrame frame = MakeToneFrame(452.9f, 8000, 4096);
	REQUIRE(pipeline->SetSetting("NoteDetector", "A440_TUNING", 440.0, error));
	const auto atDefault = pipeline->ProcessFrame(frame);
	for (const auto& note : atDefault->Context->Notes)
		CHECK(note.Midi != 69);

	REQUIRE(pipeline->SetSetting("NoteDetector", "A440_TUNING", 452.9, error));
	const auto retuned = pipeline->ProcessFrame(frame);
	bool foundA4 = false;
	for (const auto& note : retuned->Context->Notes)
	{
		if (note.Midi != 69)
			continue;
		foundA4 = true;
		CHECK(std::abs(note.ErrorCents) < 5.0f);
	}
	CHECK(foundA4);
}

TEST_CASE("a reset setting returns to the stage's default, in the schema and in the stage")
{
	std::unique_ptr<Adagio::AnalysisPipeline> pipeline = MakePipeline();
	std::string error;
	const Adagio::AudioFrame frame = MakeToneFrame(452.9f, 8000, 4096);
	const auto hasA4 = [&]()
	{
		const auto result = pipeline->ProcessFrame(frame);
		for (const auto& note : result->Context->Notes)
		{
			if (note.Midi == 69)
				return true;
		}
		return false;
	};

	REQUIRE(pipeline->SetSetting("NoteDetector", "A440_TUNING", 452.9, error));
	REQUIRE(pipeline->SetSetting("NoteDetector", "ERROR_THRESHOLD", 10.0, error));
	REQUIRE(pipeline->SetSetting("PeakExtractor", "MAX_PEAKS", 3, error));
	REQUIRE(hasA4());

	pipeline->ResetSetting("NoteDetector", "A440_TUNING");
	CHECK(FindSetting(pipeline->GetSchemaJson(), "NoteDetector", "A440_TUNING").at("value") == doctest::Approx(440.0));
	CHECK_FALSE(hasA4());

	// Only that key: the stage's other settings and every other stage's keep their values.
	CHECK(FindSetting(pipeline->GetSchemaJson(), "NoteDetector", "ERROR_THRESHOLD").at("value") == doctest::Approx(10.0));
	CHECK(FindSetting(pipeline->GetSchemaJson(), "PeakExtractor", "MAX_PEAKS").at("value") == 3);

	// Nothing to reset is not an error.
	pipeline->ResetSetting("NoteDetector", "A440_TUNING");
	pipeline->ResetSetting("NoSuchStage", "A440_TUNING");
	CHECK(FindSetting(pipeline->GetSchemaJson(), "NoteDetector", "A440_TUNING").at("value") == doctest::Approx(440.0));
}

// A stage's name is the key its settings are stored and sent under. It used to be
// derived from typeid, which only reads this way on MSVC; now each stage spells it,
// and a rename that changed a key would break every client's stored settings.
TEST_CASE("the built-in pipelines' stages keep their settings keys, in pipeline order")
{
	const std::vector<std::string> hps = {
		"FFTProcessor", "SpectrumFilterProcessor", "HPSDownsamplerProcessor", "PeakExtractor",
		"PresenceFilter", "NoteDetector", "KeyDetector", "KeyGate", "ChordPredictor"
	};
	CHECK(BuiltInStageNames("hps") == hps);

	const std::vector<std::string> partialTracking = {
		"FFTProcessor", "SpectrumFilterProcessor", "PartialExtractor", "HarmonicGrouper",
		"NoteSelector", "PresenceFilter", "NoteDetector", "KeyDetector", "KeyGate", "ChordPredictor"
	};
	CHECK(BuiltInStageNames("partialTracking") == partialTracking);

	const std::vector<std::string> constantQ = {
		"CQTProcessor", "CQTHarmonicSuppressor", "PeakExtractor", "PresenceFilter", "NoteDetector", "KeyDetector", "KeyGate", "ChordPredictor"
	};
	CHECK(BuiltInStageNames("constantQ") == constantQ);
}

TEST_CASE("a stored value a stage refuses is a warning, and the stage keeps its default")
{
	const Adagio::PipelineDefinition definition{
		.ID = "mine",
		.Name = "Mine",
		.Stages = { { "NoteDetector", { {"ERROR_THRESHOLD", 999.0}, {"TUNING_WINDOW", 2.0} } } }
	};
	std::vector<std::string> warnings;
	const nlohmann::json schema = Adagio::AnalysisService::BuildPipeline(definition, warnings)->GetSchemaJson();

	REQUIRE(warnings.size() == 1);
	CHECK(warnings[0].find("mine / NoteDetector / ERROR_THRESHOLD") != std::string::npos);
	CHECK(FindSetting(schema, "NoteDetector", "ERROR_THRESHOLD").at("value") == doctest::Approx(25.0));
	CHECK(FindSetting(schema, "NoteDetector", "TUNING_WINDOW").at("value") == doctest::Approx(2.0));
}

TEST_CASE("the stored values are the changes, and A4 alone is per track")
{
	std::unique_ptr<Adagio::AnalysisPipeline> pipeline = MakePipeline();
	std::string error;
	REQUIRE(pipeline->SetSetting("NoteDetector", "A440_TUNING", 442.0, error));
	REQUIRE(pipeline->SetSetting("NoteDetector", "ERROR_THRESHOLD", 10.0, error));

	// { stage: { key: value } }, as PipelineStore keeps them, with every stage listed.
	const nlohmann::json values = pipeline->GetValuesJson();
	CHECK(values.size() == 3);
	CHECK(values.at("FFTProcessor") == nlohmann::json::object());
	CHECK(values.at("NoteDetector").size() == 1);
	CHECK(values.at("NoteDetector").at("ERROR_THRESHOLD") == doctest::Approx(10.0));
	CHECK_FALSE(values.at("NoteDetector").contains("A440_TUNING"));

	CHECK(pipeline->GetPerTrackValuesJson() == nlohmann::json{ {"NoteDetector", { {"A440_TUNING", 442.0} }} });
}

TEST_CASE("restoring every default leaves the pipeline readable and running")
{
	const Adagio::AudioFrame frame = MakeToneFrame(440.0f, 8000, 4096);
	std::unique_ptr<Adagio::AnalysisPipeline> pipeline = MakePipeline();
	std::string error;
	REQUIRE(pipeline->SetSetting("FFTProcessor", "WINDOW", "Hann", error));
	REQUIRE(pipeline->SetSetting("PeakExtractor", "MAX_PEAKS", 1, error));
	REQUIRE(pipeline->SetSetting("NoteDetector", "A440_TUNING", 442.0, error));
	REQUIRE(pipeline->ProcessFrame(frame)->Context->Peaks.size() == 1);

	// It used to store null for each stage, which the schema, the values and the next frame all threw on.
	pipeline->ResetAllSettings();
	const nlohmann::json schema = pipeline->GetSchemaJson();
	CHECK(FindSetting(schema, "FFTProcessor", "WINDOW").at("value") == "Hamming");
	CHECK(FindSetting(schema, "NoteDetector", "A440_TUNING").at("value") == doctest::Approx(440.0));
	CHECK(pipeline->GetValuesJson().at("PeakExtractor") == nlohmann::json::object());
	CHECK(pipeline->ProcessFrame(frame)->Context->Peaks.size() > 1);
	CHECK(pipeline->SetSetting("PeakExtractor", "MAX_PEAKS", 2, error));
}

TEST_CASE("a pipeline switch carries the A4 reference over")
{
	Adagio::AnalysisService service(MakePipeline());
	std::string error;
	REQUIRE(service.SetSetting("NoteDetector", "A440_TUNING", 442.0, error));
	REQUIRE(service.SetSetting("NoteDetector", "ERROR_THRESHOLD", 10.0, error));

	Adagio::PipelineStore store(std::filesystem::path{});
	store.Load();
	std::vector<std::string> warnings;
	service.SwitchPipeline(Adagio::AnalysisService::BuildPipeline(*store.Find("hps"), warnings));

	const nlohmann::json schema = service.GetSchemaJson();
	CHECK(schema.at("stages").size() == 9);
	CHECK(FindSetting(schema, "NoteDetector", "A440_TUNING").at("value") == doctest::Approx(442.0));
	// Only the per-track value: the rest are the new pipeline's own (hps's 50, not the stage's 25).
	CHECK(FindSetting(schema, "NoteDetector", "ERROR_THRESHOLD").at("value") == doctest::Approx(50.0));
}

TEST_CASE("a pipeline default is what the schema reports and what the first frame runs with")
{
	const Adagio::AudioFrame frame = MakeToneFrame(440.0f, 8000, 4096);
	std::unique_ptr<Adagio::AnalysisPipeline> pipeline = MakePipeline();
	std::string error;
	REQUIRE(pipeline->SetDefault("PeakExtractor", "MAX_PEAKS", 1, error));

	const nlohmann::json maxPeaks = FindSetting(pipeline->GetSchemaJson(), "PeakExtractor", "MAX_PEAKS");
	CHECK(maxPeaks.at("default") == 1);
	CHECK(maxPeaks.at("value") == 1);
	// Nothing was changed, so nothing would be stored.
	CHECK(pipeline->GetValuesJson().at("PeakExtractor") == nlohmann::json::object());

	// The first frame, with no change ever made: it used to skip ApplySettings until the version moved.
	CHECK(pipeline->ProcessFrame(frame)->Context->Peaks.size() == 1);
}

TEST_CASE("a reset returns to the pipeline's default, not the stage's")
{
	const Adagio::AudioFrame frame = MakeToneFrame(440.0f, 8000, 4096);
	std::unique_ptr<Adagio::AnalysisPipeline> pipeline = MakePipeline();
	std::string error;
	REQUIRE(pipeline->SetDefault("PeakExtractor", "MAX_PEAKS", 1, error));

	REQUIRE(pipeline->SetSetting("PeakExtractor", "MAX_PEAKS", 3, error));
	REQUIRE(pipeline->ProcessFrame(frame)->Context->Peaks.size() > 1);
	pipeline->ResetSetting("PeakExtractor", "MAX_PEAKS");
	CHECK(FindSetting(pipeline->GetSchemaJson(), "PeakExtractor", "MAX_PEAKS").at("value") == 1);
	CHECK(pipeline->ProcessFrame(frame)->Context->Peaks.size() == 1);

	REQUIRE(pipeline->SetSetting("PeakExtractor", "MAX_PEAKS", 3, error));
	REQUIRE(pipeline->ProcessFrame(frame)->Context->Peaks.size() > 1);
	pipeline->ResetAllSettings();
	CHECK(FindSetting(pipeline->GetSchemaJson(), "PeakExtractor", "MAX_PEAKS").at("value") == 1);
	CHECK(pipeline->ProcessFrame(frame)->Context->Peaks.size() == 1);
}

TEST_CASE("a pipeline default is checked like a setting, and A4 can't have one")
{
	std::unique_ptr<Adagio::AnalysisPipeline> pipeline = MakePipeline();
	std::string error;

	CHECK_FALSE(pipeline->SetDefault("NoSuchStage", "MAX_PEAKS", 1, error));
	CHECK(error.find("NoSuchStage") != std::string::npos);

	CHECK_FALSE(pipeline->SetDefault("PeakExtractor", "NO_SUCH_KEY", 1, error));
	CHECK(error.find("NO_SUCH_KEY") != std::string::npos);

	CHECK_FALSE(pipeline->SetDefault("PeakExtractor", "MAX_PEAKS", 0, error));
	CHECK(error.find("between") != std::string::npos);

	CHECK_FALSE(pipeline->SetDefault("NoteDetector", "A440_TUNING", 442.0, error));
	CHECK(error.find("per track") != std::string::npos);

	// None of them took effect.
	const nlohmann::json schema = pipeline->GetSchemaJson();
	CHECK(FindSetting(schema, "PeakExtractor", "MAX_PEAKS").at("default") == 16);
	CHECK(FindSetting(schema, "NoteDetector", "A440_TUNING").at("default") == doctest::Approx(440.0));
}

TEST_CASE("a value equal to the default is not a change, even widened from a float")
{
	std::unique_ptr<Adagio::AnalysisPipeline> pipeline = MakePipeline();
	std::string error;
	// 0.05f reaches the schema as the double 0.0500000007; a client that types 0.05 sends 0.05.
	REQUIRE(pipeline->SetDefault("PeakExtractor", "SCORE_THRESHOLD", 0.05f, error));
	const nlohmann::json widened = FindSetting(pipeline->GetSchemaJson(), "PeakExtractor", "SCORE_THRESHOLD").at("default");
	REQUIRE(widened.get<double>() != 0.05);

	REQUIRE(pipeline->SetSetting("PeakExtractor", "SCORE_THRESHOLD", 0.3, error));
	REQUIRE(pipeline->GetValuesJson().at("PeakExtractor").contains("SCORE_THRESHOLD"));

	// Setting the default back, as the Settings tab's reset does, erases the change.
	CHECK(pipeline->SetSetting("PeakExtractor", "SCORE_THRESHOLD", widened, error));
	CHECK(pipeline->GetValuesJson().at("PeakExtractor") == nlohmann::json::object());

	REQUIRE(pipeline->SetSetting("PeakExtractor", "SCORE_THRESHOLD", 0.3, error));
	CHECK(pipeline->SetSetting("PeakExtractor", "SCORE_THRESHOLD", 0.05, error));
	CHECK(pipeline->GetValuesJson().at("PeakExtractor") == nlohmann::json::object());

	// And the stage's own default is a change once the pipeline has another.
	CHECK(pipeline->SetSetting("PeakExtractor", "SCORE_THRESHOLD", 0.25, error));
	CHECK(pipeline->GetValuesJson().at("PeakExtractor").at("SCORE_THRESHOLD") == doctest::Approx(0.25));
}

TEST_CASE("a built pipeline takes its defaults before its stored values")
{
	const Adagio::PipelineDefinition definition{
		.ID = "mine",
		.Name = "Mine",
		.Stages = { { "NoteDetector", { {"ERROR_THRESHOLD", 12.0}, {"TUNING_WINDOW", 2.0} }, { {"ERROR_THRESHOLD", 12.0}, {"A440_TUNING", 442.0} } } }
	};
	std::vector<std::string> warnings;
	const std::unique_ptr<Adagio::AnalysisPipeline> pipeline = Adagio::AnalysisService::BuildPipeline(definition, warnings);

	REQUIRE(warnings.size() == 1);
	CHECK(warnings[0].rfind("Ignoring default mine / NoteDetector / A440_TUNING: ", 0) == 0);

	const nlohmann::json schema = pipeline->GetSchemaJson();
	CHECK(FindSetting(schema, "NoteDetector", "ERROR_THRESHOLD").at("default") == doctest::Approx(12.0));
	CHECK(FindSetting(schema, "NoteDetector", "TUNING_WINDOW").at("value") == doctest::Approx(2.0));
	// The stored 12 is the pipeline's default, so it's no longer a change.
	CHECK(pipeline->GetValuesJson().at("NoteDetector") == nlohmann::json{ {"TUNING_WINDOW", 2.0} });
}

TEST_CASE("a pipeline switch brings the new pipeline's defaults and carries A4 over")
{
	Adagio::AnalysisService service(MakePipeline());
	std::string error;
	REQUIRE(service.SetSetting("NoteDetector", "A440_TUNING", 442.0, error));

	const Adagio::PipelineDefinition definition{
		.ID = "mine",
		.Name = "Mine",
		.Stages = { { "NoteDetector", nlohmann::json::object(), { {"ERROR_THRESHOLD", 12.0} } } }
	};
	std::vector<std::string> warnings;
	service.SwitchPipeline(Adagio::AnalysisService::BuildPipeline(definition, warnings));
	REQUIRE(warnings.empty());

	const nlohmann::json schema = service.GetSchemaJson();
	CHECK(FindSetting(schema, "NoteDetector", "ERROR_THRESHOLD").at("value") == doctest::Approx(12.0));
	CHECK(FindSetting(schema, "NoteDetector", "A440_TUNING").at("value") == doctest::Approx(442.0));
}
