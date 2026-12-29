#include "BeatAnalysis.h"
#include "../Neural/BeatThisNN.h"
#include "LogMelSpectrogram.h"

#include <algorithm>
#include <cmath>

namespace Adagio
{
	namespace
	{
		const BeatThisNN& SharedNeuralNet()
		{
			static const BeatThisNN nn;
			return nn;
		}

		double Sigmoid(float logit)
		{
			return 1.0 / (1.0 + std::exp(-(double)logit));
		}

		double MedianTempo(const std::vector<double>& times)
		{
			if (times.size() < 2)
				return 0.0;

			std::vector<double> gaps;
			for (size_t i = 1; i < times.size(); i++)
				gaps.push_back(times[i] - times[i - 1]);

			std::nth_element(gaps.begin(), gaps.begin() + gaps.size() / 2, gaps.end());
			return 60.0 / gaps[gaps.size() / 2];
		}
	}

	BeatAnalysis::BeatAnalysis(std::string path, Listener onChange)
		: m_OnChange(std::move(onChange)), m_Path(std::move(path))
	{}

	int BeatAnalysis::GetSampleRate() const
	{
		return LogMelSpectrogram::SAMPLE_RATE;
	}

	void BeatAnalysis::Run(std::span<const float> samples, std::stop_token stopToken)
	{
		const int numFrames = LogMelSpectrogram::FrameCount(samples.size());
		std::vector<float> spectrogram((size_t)numFrames * LogMelSpectrogram::BANDS);

		LogMelSpectrogram mel;
		mel.Compute(samples, 0, numFrames, spectrogram);

		const std::vector<BeatThisNN::Chunk> chunks = BeatThisNN::SplitTrack(numFrames);
		std::vector<float> logits((size_t)numFrames * 2);

		Parallelise((int)chunks.size(), stopToken, [&](int, int chunk)
			{
				SharedNeuralNet().RunChunk(spectrogram, numFrames, chunks[chunk], logits, stopToken);
			});

		if (stopToken.stop_requested())
			return;

		{
			std::lock_guard lock(m_Mutex);
			m_BeatProbabilities.resize(numFrames);
			m_DownbeatProbabilities.resize(numFrames);

			for (int frame = 0; frame < numFrames; frame++)
			{
				m_BeatProbabilities[frame] = (float)Sigmoid(logits[(size_t)frame * 2]);
				m_DownbeatProbabilities[frame] = (float)Sigmoid(logits[(size_t)frame * 2 + 1]);
			}

			m_HaveActivations = true;
		}

		Retrack();
	}

	void BeatAnalysis::OnRunEnded(const std::string & error)
	{
		if (error.empty())
			return;

		nlohmann::json errorJson;
		{
			std::lock_guard lock(m_Mutex);
			m_State = State::Failed;
			m_Error = error;
			errorJson = ToJsonLocked();
		}

		m_OnChange(errorJson);
	}

	bool BeatAnalysis::SetHints(const Hints & hints, std::string & outError)
	{
		if (hints.BeatsPerBar != 0 && (hints.BeatsPerBar < Protocol::BeatsPerBarMin || hints.BeatsPerBar > Protocol::BeatsPerBarMax))
		{
			outError = "Beats per bar must be 0 (the tracker chooses 3 or 4), or from " + std::to_string(Protocol::BeatsPerBarMin)
				+ " to " + std::to_string(Protocol::BeatsPerBarMax) + ".";
			return false;
		}

		if (!(hints.MinBpm >= Protocol::TempoMin && hints.MaxBpm <= Protocol::TempoMax && hints.MaxBpm >= hints.MinBpm * 1.25))
		{
			outError = "The tempo range must lie within " + std::to_string((int)Protocol::TempoMin) + " to " + std::to_string((int)Protocol::TempoMax)
				+ " BPM, its top at least a quarter above its bottom.";
			return false;
		}

		bool haveActivations;
		{
			std::lock_guard lock(m_Mutex);
			m_Hints = hints;
			m_HintsVersion++;
			haveActivations = m_HaveActivations;
		}

		if (haveActivations)
			Retrack();

		return true;
	}

	nlohmann::json BeatAnalysis::ToJson() const
	{
		std::lock_guard lock(m_Mutex);
		return ToJsonLocked();
	}

	void BeatAnalysis::Retrack()
	{
		Hints hints;
		int hintsVersion;
		{
			std::lock_guard lock(m_Mutex);
			hints = m_Hints;
			hintsVersion = m_HintsVersion;
		}

		BarTracker::Settings retrackSettings;
		retrackSettings.BeatsPerBar = hints.BeatsPerBar == 0 ? std::vector<int>{ 3, 4 } : std::vector<int>{ hints.BeatsPerBar };
		retrackSettings.MinBpm = hints.MinBpm;
		retrackSettings.MaxBpm = hints.MaxBpm;

		BarTracker::Result retrackResult = BarTracker::Track(m_BeatProbabilities, m_DownbeatProbabilities, FPS, retrackSettings);

		nlohmann::json json;
		{
			std::lock_guard lock(m_Mutex);

			if (hintsVersion != m_HintsVersion)
				return;

			m_Tracked = std::move(retrackResult);
			m_Tempo = MedianTempo(m_Tracked.Times);
			m_State = State::Ready;
			json = ToJsonLocked();
		}

		m_OnChange(json);
	}

	nlohmann::json BeatAnalysis::ToJsonLocked() const
	{
		static constexpr const char* STATE_NAMES[] = { "building", "ready", "failed" };
		nlohmann::json json = {
			{ "path", m_Path },
			{ "state", STATE_NAMES[(int)m_State] },
			{ "hints",{ { "beatsPerBar", m_Hints.BeatsPerBar },{ "minBpm", m_Hints.MinBpm },{ "maxBpm", m_Hints.MaxBpm } } },
		};

		if (m_State == State::Failed)
			json["error"] = m_Error;
		if (m_State != State::Ready)
			return json;

		std::vector<double> times(m_Tracked.Times.size());

		for (size_t i = 0; i < times.size(); i++)
			times[i] = std::round(m_Tracked.Times[i] * 10000.0) / 10000.0;

		json["beatsPerBar"] = m_Tracked.BeatsPerBar;
		json["tempo"] = std::round(m_Tempo * 10.0) / 10.0;
		json["times"] = std::move(times);
		json["beatNumbers"] = m_Tracked.BeatNumbers;

		return json;
	}
}