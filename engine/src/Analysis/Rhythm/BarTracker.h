#pragma once

#include <vector>
#include <span>

namespace Adagio
{
	class BarTracker
	{
	public:
		struct Settings
		{
			std::vector<int> BeatsPerBar = { 3, 4 };
			double MinBpm = 55.0;
			double MaxBpm = 215.0;
			double TransitionLambda = 100.0;
			int ObservationLambda = 16;
		};

		struct Result
		{
			int BeatsPerBar = 0;
			std::vector<double> Times;
			std::vector<int> Frames;
			std::vector<int> BeatNumbers;
			std::vector<double> LogProbabilities;
		};

		static Result Track(std::span<const float> beatProbabilities, std::span<const float> downbeatProbabilities, double fps, const Settings& settings);
	};
}