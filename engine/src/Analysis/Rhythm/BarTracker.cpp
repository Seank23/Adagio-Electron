#include "BarTracker.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>

namespace Adagio
{
	namespace
	{
		constexpr double EPSILON = 1e-5;

		struct BarModel
		{
			int BeatsPerBar = 0;
			std::vector<int> Intervals;
			std::vector<int> Beats;
			std::vector<int> StateBeat, StateTempo, StatePosition;
			std::vector<uint8_t> Observations; // 0 between beats, 1 a beat, 2 a downbeat
			std::vector<double> LogTransition;
			int NumStates = 0;

			int GetIntervalCount() const { return (int)Intervals.size(); }
			int GetLast(int beat, int tempo) const { return Beats[beat * GetIntervalCount() + tempo] + Intervals[tempo] - 1; }

			BarModel(int beatsPerBar, double fps, const BarTracker::Settings& settings)
				: BeatsPerBar(beatsPerBar)
			{
				const int shortestInterval = (int)std::lround(60.0 * fps / settings.MaxBpm);
				const int longestInterval = (int)std::lround(60.0 * fps / settings.MinBpm);

				for (int interval = std::max(1, shortestInterval); interval <= longestInterval; interval++)
					Intervals.push_back(interval);

				const int intervalCount = GetIntervalCount();
				Beats.resize((size_t)beatsPerBar * intervalCount);

				for (int beat = 0; beat < beatsPerBar; beat++)
				{
					for (int tempo = 0; tempo < intervalCount; tempo++)
					{
						Beats[beat * intervalCount + tempo] = NumStates;
						for (int position = 0; position < Intervals[tempo]; position++)
						{
							StateBeat.push_back(beat);
							StateTempo.push_back(tempo);
							StatePosition.push_back(position);
							const bool inBeat = position < Intervals[tempo] / (double)settings.ObservationLambda;
							Observations.push_back(inBeat ? (beat == 0 ? 2 : 1) : 0);
						}
						NumStates += Intervals[tempo];
					}
				}

				LogTransition.assign((size_t)intervalCount * intervalCount, -std::numeric_limits<double>::infinity());

				for (int from = 0; from < intervalCount; from++)
				{
					std::vector<double> row(intervalCount);
					double total = 0.0;

					for (int to = 0; to < intervalCount; to++)
					{
						const double p = std::exp(-settings.TransitionLambda * std::abs((double)Intervals[to] / Intervals[from] - 1.0));
						row[to] = p > std::numeric_limits<double>::epsilon() ? p : 0.0;
						total += row[to];
					}

					for (int to = 0; to < intervalCount; to++)
					{
						if (row[to] > 0.0)
							LogTransition[(size_t)from * intervalCount + to] = std::log(row[to] / total);
					}
				}
			}

			double Decode(const std::vector<double>& logObservation, int numFrames, std::vector<int>& outPath) const
			{
				const int intervalCount = GetIntervalCount();
				std::vector<double> delta(NumStates), next(NumStates);
				std::vector<int16_t> backPointers((size_t)numFrames * BeatsPerBar * intervalCount, 0);

				const double startState = -std::log((double)NumStates);
				for (int state = 0; state < NumStates; state++)
					delta[state] = startState + logObservation[Observations[state]];

				for (int frame = 1; frame < numFrames; frame++)
				{
					for (int state = 1; state < NumStates; state++)
						next[state] = delta[state - 1];

					for (int beat = 0; beat < BeatsPerBar; beat++)
					{
						const int previousBeat = (beat + BeatsPerBar - 1) % BeatsPerBar;

						for (int to = 0; to < intervalCount; to++)
						{
							double bestScore = -std::numeric_limits<double>::infinity();
							int bestFrom = 0;

							for (int from = 0; from < intervalCount; from++)
							{
								const double score = delta[GetLast(previousBeat, from)] + LogTransition[(size_t)from * intervalCount + to];
								if (score > bestScore)
								{
									bestScore = score;
									bestFrom = from;
								}
							}

							next[Beats[beat * intervalCount + to]] = bestScore;
							backPointers[((size_t)frame * BeatsPerBar + beat) * intervalCount + to] = (int16_t)bestFrom;
						}
					}

					const double* observation = &logObservation[(size_t)frame * 3];
					for (int state = 0; state < NumStates; state++)
						delta[state] = next[state] + observation[Observations[state]];
				}

				int state = (int)(std::max_element(delta.begin(), delta.end()) - delta.begin());
				const double bestScore = delta[state];
				outPath.resize(numFrames);

				for (int frame = numFrames - 1; frame >= 0; frame--)
				{
					outPath[frame] = state;

					if (frame == 0)
						break;
					if (StatePosition[state] == 0)
					{
						const int beat = StateBeat[state];
						const int from = backPointers[((size_t)frame * BeatsPerBar + beat) * intervalCount + StateTempo[state]];
						state = GetLast((beat + BeatsPerBar - 1) % BeatsPerBar, from);
					}
					else
					{
						state--;
					}
				}

				return bestScore;
			}
		};

		double Refine(std::span<const float> activation, int frame)
		{
			if (frame <= 0 || frame >= (int)activation.size() - 1)
				return frame;
			const double a = activation[frame - 1], b = activation[frame], c = activation[frame + 1];
			const double curve = a - 2.0 * b + c;
			if (curve >= 0.0)
				return frame;
			return frame + std::clamp(0.5 * (a - c) / curve, -0.5, 0.5);
		}
	}

	BarTracker::Result BarTracker::Track(std::span<const float> beatProbabilities, std::span<const float> downbeatProbabilities, double fps, const Settings& settings)
	{
		Result result;
		const int numFrames = (int)std::min(beatProbabilities.size(), downbeatProbabilities.size());

		if (numFrames < 2 || settings.BeatsPerBar.empty())
			return result;

		std::vector<double> logObservation((size_t)numFrames * 3);
		std::vector<float> activation(numFrames);

		for (int frame = 0; frame < numFrames; frame++)
		{
			const double beatOnly = std::max((double)beatProbabilities[frame] - downbeatProbabilities[frame], EPSILON / 2);
			const double downbeat = std::max((double)downbeatProbabilities[frame], EPSILON / 2);
			const double betweenBeats = std::max((1.0 - beatOnly - downbeat) / (settings.ObservationLambda - 1), EPSILON / 2);

			logObservation[(size_t)frame * 3] = std::log(betweenBeats);
			logObservation[(size_t)frame * 3 + 1] = std::log(beatOnly);
			logObservation[(size_t)frame * 3 + 2] = std::log(downbeat);

			activation[frame] = std::max(beatProbabilities[frame], downbeatProbabilities[frame]);
		}

		double bestProbability = -std::numeric_limits<double>::infinity();
		std::vector<int> bestPath, path;
		const BarModel* bestModel = nullptr;

		std::vector<BarModel> models;
		models.reserve(settings.BeatsPerBar.size());

		for (int beatsPerBar : settings.BeatsPerBar)
		{
			models.emplace_back(beatsPerBar, fps, settings);
			const double logProbability = models.back().Decode(logObservation, numFrames, path);
			result.LogProbabilities.push_back(logProbability);

			if (logProbability > bestProbability)
			{
				bestProbability = logProbability;
				bestPath = path;
				bestModel = &models.back();
				result.BeatsPerBar = beatsPerBar;
			}
		}

		if (!bestModel)
			return result;

		const BarModel& bestModelRef = *bestModel;
		for (int frame = 0; frame < numFrames; frame++)
		{
			if (bestModelRef.Observations[bestPath[frame]] == 0)
				continue;

			int end = frame;
			while (end + 1 < numFrames && bestModelRef.Observations[bestPath[end + 1]] != 0 && bestModelRef.StateBeat[bestPath[end + 1]] == bestModelRef.StateBeat[bestPath[end]])
				end++;

			const int peak = (int)(std::max_element(activation.begin() + frame, activation.begin() + end + 1) - activation.begin());

			result.Frames.push_back(peak);
			result.BeatNumbers.push_back(bestModelRef.StateBeat[bestPath[peak]] + 1);
			result.Times.push_back(Refine(activation, peak) / fps);
			frame = end;
		}
		return result;
	}
}