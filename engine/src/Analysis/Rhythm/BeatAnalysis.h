#pragma once
#include "../OfflineProcessor.h"
#include "BarTracker.h"
#include "Protocol.generated.h"

#include <nlohmann/json.hpp>

#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace Adagio
{
	class BeatAnalysis : public OfflineProcessor
	{
	public:
		static constexpr std::string_view Name = "Beats";
		static constexpr double FPS = 50.0;

		struct Hints
		{
			int BeatsPerBar = 0;
			double MinBpm = Protocol::TempoLowDefault;
			double MaxBpm = Protocol::TempoHighDefault;
		};

		using Listener = std::function<void(const nlohmann::json&)>;

		BeatAnalysis(std::string path, Listener onChange);

		virtual std::string_view GetName() const override { return Name; }
		virtual int GetSampleRate() const override;

		virtual void Run(std::span<const float> samples, std::stop_token stopToken) override;
		virtual void OnRunEnded(const std::string& error) override;

		bool SetHints(const Hints& hints, std::string& outError);
		nlohmann::json ToJson() const;

	private:
		enum class State { Building, Ready, Failed };

		void Retrack();
		nlohmann::json ToJsonLocked() const;

		Listener m_OnChange;
		std::string m_Path;

		mutable std::mutex m_Mutex;
		State m_State = State::Building;
		std::string m_Error;
		Hints m_Hints;
		int m_HintsVersion = 0;
		bool m_HaveActivations = false;

		std::vector<float> m_BeatProbabilities;
		std::vector<float> m_DownbeatProbabilities;
		BarTracker::Result m_Tracked;
		double m_Tempo = 0.0;
	};
}