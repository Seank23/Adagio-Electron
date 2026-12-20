#pragma once
#include <deque>
#include <mutex>
#include <vector>
#include <memory>
#include <optional>
#include "AudioFrame.h"
#include "FrequencyAxis.h"

#include <nlohmann/json.hpp>

namespace Adagio
{
	class AnalysisStage;

	struct Peak
	{
		float Frequency = 0.0f;
		float Magnitude = 0.0f;
		float Score = 0.0f;
	};

	struct TrackedNote
	{
		Peak LastPeak;
		float Presence = 0.0f;
		bool On = false;
		float OctaveHeld = 0.0f;
	};

	struct Note
	{
		std::string Name;
		int Midi = 0;
		Peak PeakInfo;
		float ErrorCents = 0.0f;
		double Timestamp = 0.0;
	};

	struct Chord
	{
		std::string Name;
		std::string Root;
		int RootClass = -1;
		std::string Quality;
		std::vector<Note> Notes;
		double RootPresenceSeconds = 0.0;
		int NumExtentions = 0;
		int FifthOmitted = 0;
		double Probability = 0.0;
	};

	struct KeySignature
	{
		std::string Name;
		std::string Tonic;
		int TonicClass = -1;
		std::string ModeName;
		std::array<int, 7> Scale{};
		
		std::string Modal;
		std::string ModalTonic;
		int ModalTonicClass = -1;
	};

	struct NoteFrame
	{
		double Timestamp = 0.0;
		double DeltaTime = 0.0;
		std::vector<Note> Notes;
	};

	struct PersistentData
	{
		std::deque<NoteFrame> ChordFrames;
		std::array<double, 12> NoteClassAccumulator = { 0.0 };
		std::array<double, 12> ChordRootAccumulator = { 0.0 };
		std::map<int, float> FreqAccumulator;
		Chord PreviousChord;
		int LastChordRoot = -1;
		double KeyHeardSeconds = 0.0;
		double KeyScaleSeconds = 0.0;
		int KeyScale = -1;
		
		double TuningErrorSum = 0.0;
		double TuningErrorWeight = 0.0;
		float TuningReference = 0.0f;

		kfr::univector<float> MaskedMagnitudes;
		float MaskedBinHz = 0.0f;
		float MaskedReference = 0.0f;
		double MaskedTimestamp = 0.0;

		std::vector<TrackedNote> TrackedNotes;
		double TrackedTimestamp = 0.0;

		std::map<int, double> GateHeldSeconds;
		double GateTimestamp = 0.0;
	};

	struct AnalysisContext
	{
		const AudioFrame& Frame;
		PersistentData* PersistentData = nullptr;

		std::unique_ptr<FrequencyAxis> FreqAxis;

		kfr::univector<float> Samples;
		kfr::univector<float> Windowed;
		kfr::univector<kfr::complex<float>> Spectrum;
		kfr::univector<float> Magnitudes;
		std::vector<float> BinSmoothingSeconds;
		std::vector<Peak> Peaks;
		int Harmonics = 0;

		std::vector<Note> Notes;
		std::optional<float> AvgTuningError;
		std::map<int, float> KeyFrequencyHistogram;
		std::map<int, float> ChordFrequencyHistogram;
		std::vector<Chord> PredictedChords;
		KeySignature PredictedKey;
	};

	struct AnalysisResult
	{
		std::unique_ptr<AnalysisContext> Context;
		float MaxMagnitude = 0.0f;
		float SampleRate = 0.0f;
		double Timestamp = 0.0;
		float ExecutionTimeMs = 0.0f;
	};

	class AnalysisPipeline
	{
	public:
		AnalysisPipeline();
		~AnalysisPipeline();

		void AddStage(std::unique_ptr<AnalysisStage> stage);
		std::unique_ptr<AnalysisResult> ProcessFrame(const AudioFrame& frame);
		std::vector<std::string_view> RequiredOfflineAnalysis() const;

		void ResetPersistentData();

		nlohmann::json GetSchemaJson() const;
		nlohmann::json GetValuesJson() const;
		nlohmann::json GetPerTrackValuesJson() const;

		// Only while the pipeline is being built: m_Defaults has no lock, so nothing may be running.
		bool SetDefault(const std::string& stage, const std::string& key, const nlohmann::json& value, std::string& outError);
		bool SetSetting(const std::string& stage, const std::string& key, const nlohmann::json& value, std::string& outError);
		void ResetSetting(const std::string& stage, const std::string& key);
		void ResetAllSettings();
		void ResetPerTrackSettings();

		static nlohmann::json GetResultJson(const AnalysisResult& result);

	private:
		static bool CheckSetting(const nlohmann::json& definition, const std::string& key, const nlohmann::json& value, std::string& outError);

		const AnalysisStage* FindStage(const std::string& name) const;
		nlohmann::json DefaultsFor(const AnalysisStage& stage) const;
		nlohmann::json CollectValues(bool perTrack) const;

		std::vector<std::unique_ptr<AnalysisStage>> m_Stages;
		// { stage: { key: value } }, only the keys this pipeline gives a default other than the stage's own.
		nlohmann::json m_Defaults;
		// Written by the command thread, read by the analysis thread once per frame.
		mutable std::mutex m_SettingsMutex;
		nlohmann::json m_Settings;
		std::atomic<int> m_SettingsVersion{ 0 };
		int m_CurrentSettingsVersion = -1;

		std::unique_ptr<PersistentData> m_PersistentData;
	};
}
