#include "PipelineStore.h"
#include "AnalysisPipeline.h"
#include "Stages/ChordPredictor.h"
#include "Stages/CQTProcessor.h"
#include "Stages/FFTProcessor.h"
#include "Stages/HPSDownsamplerProcessor.h"
#include "Stages/KeyDetector.h"
#include "Stages/KeyGate.h"
#include "Stages/NoteDetector.h"
#include "Stages/PeakExtractor.h"
#include "Stages/SpectrumFilterProcessor.h"
#include "Stages/PresenceFilter.h"
#include "Stages/CQTHarmonicSuppressor.h"
#include "Stages/NeuralHarmonicSuppressor.h"
#include "../Core/MessageQueue.h"
#include "../Util/JsonUtils.h"
#include "Protocol.generated.h"

#include <algorithm>
#include <fstream>
#include <set>
#include <system_error>
#include <thread>

namespace Adagio
{
	namespace
	{
		template<typename TStage>
		std::unique_ptr<AnalysisStage> MakeStage()
		{
			return std::make_unique<TStage>();
		}

		constexpr std::pair<std::string_view, std::unique_ptr<AnalysisStage>(*)()> StageFactories[] = {
			{ FFTProcessor::Name, &MakeStage<FFTProcessor> },
			{ CQTProcessor::Name, &MakeStage<CQTProcessor> },
			{ CQTHarmonicSuppressor::Name, &MakeStage<CQTHarmonicSuppressor> },
			{ NeuralHarmonicSuppressor::Name, &MakeStage<NeuralHarmonicSuppressor> },
			{ SpectrumFilterProcessor::Name, &MakeStage<SpectrumFilterProcessor> },
			{ HPSDownsamplerProcessor::Name, &MakeStage<HPSDownsamplerProcessor> },
			{ PeakExtractor::Name, &MakeStage<PeakExtractor> },
			{ PresenceFilter::Name, &MakeStage<PresenceFilter> },
			{ NoteDetector::Name, &MakeStage<NoteDetector> },
			{ KeyDetector::Name, &MakeStage<KeyDetector> },
			{ KeyGate::Name, &MakeStage<KeyGate> },
			{ ChordPredictor::Name, &MakeStage<ChordPredictor> }
		};
	}

	std::unique_ptr<AnalysisStage> CreateStage(std::string_view name)
	{
		for (const auto& [stageName, create] : StageFactories)
		{
			if (stageName == name)
				return create();
		}
		return nullptr;
	}

	bool IsKnownStage(std::string_view name)
	{
		return std::ranges::any_of(StageFactories, [name](const auto& factory) { return factory.first == name; });
	}

	namespace
	{
		template<typename TStage>
		StageEntry BuiltInStage(typename TStage::SettingsType defaults = {})
		{
			const nlohmann::json chosen = defaults;
			const nlohmann::json stock = typename TStage::SettingsType{};

			nlohmann::json overrides = nlohmann::json::object();
			for (const auto& [key, value] : chosen.items())
			{
				if (!IsSameValue(value, stock.at(key)))
					overrides[key] = value;
			}
			return StageEntry{ std::string(TStage::Name), nlohmann::json::object(), std::move(overrides) };
		}

		nlohmann::json StockDefaults(const std::string& stageId)
		{
			std::unique_ptr<AnalysisStage> stage = CreateStage(stageId);
			if (!stage)
				return nlohmann::json::object();
			stage->Initialise();

			nlohmann::json defaults = nlohmann::json::object();
			for (const auto& [key, definition] : stage->GetSettingsSchema().items())
			{
				if (definition.contains("default"))
					defaults[key] = definition.at("default");
			}
			return defaults;
		}

		// Version 1 stored every value in force, so one equal to the stage's own default reads as left alone.
		void ConvertVersion1(std::vector<PipelineDefinition>& inOutPipelines)
		{
			for (PipelineDefinition& pipeline : inOutPipelines)
			{
				for (StageEntry& stage : pipeline.Stages)
				{
					const nlohmann::json stock = StockDefaults(stage.StageID);
					for (const auto& [key, value] : stock.items())
					{
						const auto stored = stage.Settings.find(key);
						if (stored != stage.Settings.end() && IsSameValue(*stored, value))
							stage.Settings.erase(stored);
					}
				}
			}
		}

		bool ReadPipeline(const nlohmann::json& entry, PipelineDefinition& outPipeline, std::string& outError)
		{
			const auto id = entry.find("id");
			if (!entry.is_object() || id == entry.end() || !id->is_string() || id->get<std::string>().empty())
			{
				outError = "a pipeline has no id";
				return false;
			}
			outPipeline.ID = id->get<std::string>();

			const auto name = entry.find("name");
			if (name != entry.end() && name->is_string())
				outPipeline.Name = name->get<std::string>();
			const auto description = entry.find("description");
			if (description != entry.end() && description->is_string())
				outPipeline.Description = description->get<std::string>();

			const auto stages = entry.find("stages");
			if (stages == entry.end() || !stages->is_array())
			{
				outError = "pipeline '" + outPipeline.ID + "' has no list of stages";
				return false;
			}

			for (const nlohmann::json& stage : *stages)
			{
				const auto stageName = stage.find("stage");
				if (!stage.is_object() || stageName == stage.end() || !stageName->is_string())
				{
					outError = "pipeline '" + outPipeline.ID + "' has a stage with no name";
					return false;
				}

				StageEntry stageEntry{ stageName->get<std::string>(), nlohmann::json::object() };
				const auto settings = stage.find("settings");
				if (settings != stage.end())
				{
					if (!settings->is_object())
					{
						outError = "pipeline '" + outPipeline.ID + "' has settings for " + stageEntry.StageID + " that aren't an object";
						return false;
					}
					stageEntry.Settings = *settings;
				}

				const bool listed = std::ranges::any_of(outPipeline.Stages, [&stageEntry](const StageEntry& other) { return other.StageID == stageEntry.StageID; });
				if (listed)
				{
					outError = "pipeline '" + outPipeline.ID + "' lists " + stageEntry.StageID + " twice";
					return false;
				}
				outPipeline.Stages.push_back(std::move(stageEntry));
			}
			return true;
		}

		// A built-in in the file only gives the values of the stages it still has; any other id is a custom pipeline,
		// appended as written. Fails on the first problem, since a pipeline dropped here would be gone at the next save.
		bool ReadFile(const std::filesystem::path& path, int fileVersion, std::vector<PipelineDefinition>& inOutPipelines, std::string& outActiveId, bool& outConverted, std::string& outError)
		{
			std::ifstream file(path, std::ios::binary);
			if (!file)
			{
				outError = "it couldn't be opened";
				return false;
			}

			const nlohmann::json root = nlohmann::json::parse(file, nullptr, false);
			if (root.is_discarded())
			{
				outError = "not JSON";
				return false;
			}

			const auto active = root.find("active");
			const auto pipelines = root.find("pipelines");
			if (!root.is_object() || active == root.end() || !active->is_string() || pipelines == root.end() || !pipelines->is_array())
			{
				outError = "not in the correct format: { active, pipelines: [...] }";
				return false;
			}

			int version = 1;
			const auto versionEntry = root.find("version");
			if (versionEntry != root.end())
			{
				if (!versionEntry->is_number_integer() || versionEntry->get<int>() < 1)
				{
					outError = "its version isn't a number Adagio uses";
					return false;
				}
				version = versionEntry->get<int>();
			}
			if (version > fileVersion)
			{
				outError = "it was written by a newer Adagio (version " + std::to_string(version) + ")";
				return false;
			}

			std::set<std::string> ids;
			for (const nlohmann::json& entry : *pipelines)
			{
				PipelineDefinition stored;
				if (!ReadPipeline(entry, stored, outError))
					return false;
				if (!ids.insert(stored.ID).second)
				{
					outError = "the id '" + stored.ID + "' is used twice";
					return false;
				}

				const auto builtIn = std::ranges::find_if(inOutPipelines, [&stored](const PipelineDefinition& pipeline) { return pipeline.BuiltIn && pipeline.ID == stored.ID; });
				if (builtIn != inOutPipelines.end())
				{
					for (StageEntry& stage : builtIn->Stages)
					{
						const auto value = std::ranges::find_if(stored.Stages, [&stage](const StageEntry& other) { return other.StageID == stage.StageID; });
						if (value != stored.Stages.end())
							stage.Settings = std::move(value->Settings);
					}
					continue;
				}

				if (stored.Name.empty())
				{
					outError = "pipeline '" + stored.ID + "' has no name";
					return false;
				}
				if (stored.Stages.empty())
				{
					outError = "pipeline '" + stored.ID + "' has no stages";
					return false;
				}
				for (const StageEntry& stage : stored.Stages)
				{
					if (!IsKnownStage(stage.StageID))
					{
						outError = "pipeline '" + stored.ID + "' has an unknown stage: " + stage.StageID;
						return false;
					}
				}
				inOutPipelines.push_back(std::move(stored));
			}

			outConverted = version == 1;
			if (outConverted)
				ConvertVersion1(inOutPipelines);

			outActiveId = active->get<std::string>();
			return true;
		}

		std::string SetAside(const std::filesystem::path& path, const std::string& problem)
		{
			std::filesystem::path aside = path;
			aside += ".bad";
			std::error_code error;
			std::filesystem::copy_file(path, aside, std::filesystem::copy_options::overwrite_existing, error);

			const std::string kept = error ? "Couldn't keep a copy: " + error.message() : "Kept a copy as " + aside.filename().string() + ".";
			return "Ignoring " + path.filename().string() + ": " + problem + ". " + kept;
		}

		constexpr int RENAME_RETRIES = 10;
		constexpr std::chrono::milliseconds RENAME_RETRY_DELAY{ 10 };

		// Written aside and renamed over the file, so a crash mid-write can't leave half a file.
		bool WriteFile(const std::filesystem::path& path, const std::string& text, std::string& outError)
		{
			std::filesystem::path temporary = path;
			temporary += ".tmp";

			std::ofstream file(temporary, std::ios::binary);
			file << text;
			file.close();

			std::error_code error;
			if (!file)
			{
				std::filesystem::remove(temporary, error);
				outError = temporary.filename().string() + " couldn't be written";
				return false;
			}

			// Windows refuses to replace a file that a virus scanner or another reader has open, which rarely lasts long.
			std::filesystem::rename(temporary, path, error);
			for (int retry = 0; retry < RENAME_RETRIES && error == std::errc::permission_denied; retry++)
			{
				std::this_thread::sleep_for(RENAME_RETRY_DELAY);
				std::filesystem::rename(temporary, path, error);
			}
			if (error)
			{
				outError = error.message();
				std::filesystem::remove(temporary, error);
				return false;
			}
			return true;
		}
	}

	PipelineStore::PipelineStore(const std::filesystem::path& path)
		: m_FilePath(path)
	{}

	std::vector<std::string> PipelineStore::Load()
	{
		const auto& builtin = BuiltInPipelines();
		m_Pipelines = builtin;
		m_ActivePipelineId = builtin.front().ID;
		m_IsDirty = true;

		std::error_code existsError;
		if (m_FilePath.empty() || (!std::filesystem::exists(m_FilePath, existsError) && !existsError))
			return {};

		std::vector<PipelineDefinition> pipelines = builtin;
		std::string activeId;
		bool converted = false;
		std::string error;
		if (!ReadFile(m_FilePath, FILE_VERSION, pipelines, activeId, converted, error))
			return { SetAside(m_FilePath, error) };

		m_Pipelines = std::move(pipelines);
		if (Find(activeId))
		{
			m_ActivePipelineId = activeId;
			m_IsDirty = converted;
		}
		return {};
	}

	const PipelineDefinition* PipelineStore::Find(const std::string& id) const
	{
		const auto pipeline = std::ranges::find_if(m_Pipelines, [&id](const PipelineDefinition& definition) { return definition.ID == id; });
		return pipeline != m_Pipelines.end() ? &*pipeline : nullptr;
	}

	void PipelineStore::Save()
	{
		if (!m_IsDirty)
			return;

		m_IsDirty = false;
		m_SaveDueTime.reset();
		if (m_FilePath.empty())
			return;

		nlohmann::json pipelines = nlohmann::json::array();
		for (const PipelineDefinition& pipeline : m_Pipelines)
		{
			nlohmann::json stages = nlohmann::json::array();
			for (const StageEntry& stage : pipeline.Stages)
				stages.push_back({ {"stage", stage.StageID}, {"settings", stage.Settings} });

			pipelines.push_back({
				{ "id", pipeline.ID },
				{ "name", pipeline.Name },
				{ "description", pipeline.Description },
				{ "builtIn", pipeline.BuiltIn },
				{ "stages", std::move(stages) },
			});
		}
		const nlohmann::json root = {
			{ "version", FILE_VERSION },
			{ "active", m_ActivePipelineId },
			{ "pipelines", std::move(pipelines) },
		};

		std::string error;
		if (!WriteFile(m_FilePath, root.dump(4, ' ', false, nlohmann::json::error_handler_t::replace), error))
			MessageQueue::GetInstance().Push(nlohmann::json{ {"type", Protocol::Event::Error}, {"value", "Couldn't save the analysis settings: " + error} }.dump());
	}

	void PipelineStore::SaveIfDue(std::chrono::steady_clock::time_point now)
	{
		if (!m_IsDirty)
			return;

		// A change clears the due time, so it's counted from the last change: a slider's whole drag is one write.
		if (!m_SaveDueTime)
		{
			m_SaveDueTime = now + SAVE_DELAY_MS;
			return;
		}
		if (now >= *m_SaveDueTime)
			Save();
	}

	const std::string& PipelineStore::GetActiveId() const
	{
		return m_ActivePipelineId;
	}

	const PipelineDefinition* PipelineStore::GetActivePipeline()
	{
		return Find(m_ActivePipelineId);
	}

	void PipelineStore::SetActiveId(const std::string& id)
	{
		m_ActivePipelineId = id;
		m_IsDirty = true;
		m_SaveDueTime.reset();
	}

	void PipelineStore::SetValues(const std::string& id, const nlohmann::json& values)
	{
		if (!values.is_object())
			return;
		PipelineDefinition* pipeline = const_cast<PipelineDefinition*>(Find(id));
		if (!pipeline)
			return;

		bool changed = false;
		for (StageEntry& stage : pipeline->Stages)
		{
			const auto value = values.find(stage.StageID);
			if (value != values.end() && stage.Settings != *value)
			{
				stage.Settings = *value;
				changed = true;
			}
		}
		if (changed)
		{
			m_IsDirty = true;
			m_SaveDueTime.reset();
		}
	}

	nlohmann::json PipelineStore::SummaryJson() const
	{
		nlohmann::json pipelines = nlohmann::json::array();
		for (const PipelineDefinition& pipeline : m_Pipelines)
			pipelines.push_back({ { "id", pipeline.ID }, { "name", pipeline.Name }, { "description", pipeline.Description } });
		return pipelines;
	}

	const std::vector<PipelineDefinition>& PipelineStore::BuiltInPipelines()
	{
		static const std::vector<PipelineDefinition> builtinPipelines = {
			PipelineDefinition{
				.ID = "constantQLearned",
				.Name = "Neural Constant-Q",
				.Description = "Uses the constant-Q transform to produce the spectrum, with a small neural network trained on synthetic music deciding which harmonics to suppress. Takes a few seconds to prepare when a track opens.",
				.BuiltIn = true,
				.Stages = {
					BuiltInStage<CQTProcessor>(),
					BuiltInStage<NeuralHarmonicSuppressor>(),
					BuiltInStage<PeakExtractor>({ .MAX_FREQ = 2000.0f, .MIN_PROMINENCE = 0.7f, .MIN_SNR_DB = 7.0f, .MIN_SEMITONE_DISTANCE = 0.75f, .NEIGHBOUR_SPAN = 2.5f, .NEIGHBOUR_DB = 15.0f, .SCORE_THRESHOLD = 0.0f }),
					BuiltInStage<PresenceFilter>({ .PRESENCE_WINDOW = 0.3f, .OCTAVE_HOLD = 0.5f }),
					BuiltInStage<NoteDetector>({ .ERROR_THRESHOLD = 50.0f }),
					BuiltInStage<KeyDetector>({ .ROLLING_WINDOW = 50.0f, .ALGORITHM = "Scale Match", .DETECT_MODES = "Yes" }),
					BuiltInStage<KeyGate>({ .ADJACENT_KEYS = 0 }),
					BuiltInStage<ChordPredictor>({ .ROLLING_WINDOW = 0.7f, .NOTE_COST = 0.06f, .BASS_BONUS = 1.5f, .BASS_BELOW = 200.0f })
				}
			},
			PipelineDefinition{
				.ID = "constantQ",
				.Name = "Constant-Q",
				.Description = "Uses the constant-Q transform: bins equally spaced in pitch, with shorter windows for higher notes, then picks peaks.",
				.BuiltIn = true,
				.Stages = {
					BuiltInStage<CQTProcessor>(),
					BuiltInStage<CQTHarmonicSuppressor>(),
					BuiltInStage<PeakExtractor>({ .MAX_FREQ = 2000.0f, .MIN_PROMINENCE = 0.9f, .MIN_SNR_DB = 7.0f, .MIN_SEMITONE_DISTANCE = 0.75f, .NEIGHBOUR_SPAN = 2.5f, .NEIGHBOUR_DB = 10.0f, .SCORE_THRESHOLD = 0.0f }),
					BuiltInStage<PresenceFilter>({ .OCTAVE_HOLD = 1.0f }),
					BuiltInStage<NoteDetector>({ .ERROR_THRESHOLD = 50.0f }),
					BuiltInStage<KeyDetector>({ .ROLLING_WINDOW = 50.0f, .ALGORITHM = "Scale Match", .DETECT_MODES = "Yes" }),
					BuiltInStage<KeyGate>(),
					BuiltInStage<ChordPredictor>({ .ROLLING_WINDOW = 0.5f })
				}
			},
			PipelineDefinition{
				.ID = "hps",
				.Name = "Harmonic Product Spectrum",
				.Description = "The original pipeline: multiplies downsampled spectra so fundamentals stand out, then picks peaks.",
				.BuiltIn = true,
				.Stages = {
					BuiltInStage<FFTProcessor>(),
					BuiltInStage<SpectrumFilterProcessor>(),
					BuiltInStage<HPSDownsamplerProcessor>(),
					BuiltInStage<PeakExtractor>({ .MIN_PROMINENCE = 0.75f, .MIN_SNR_DB = 3.0f, .SCORE_THRESHOLD = 0.0f }),
					BuiltInStage<PresenceFilter>(),
					BuiltInStage<NoteDetector>({ .ERROR_THRESHOLD = 50.0f }),
					BuiltInStage<KeyDetector>({ .ROLLING_WINDOW = 50.0f, .ALGORITHM = "Scale Match" }),
					BuiltInStage<KeyGate>(),
					BuiltInStage<ChordPredictor>({ .BASS_BONUS = 2.5f, .BASS_BELOW = 127.0f })
				}
			}
		};
		return builtinPipelines;
	}
}