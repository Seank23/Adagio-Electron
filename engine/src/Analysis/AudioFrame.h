#pragma once
#include <kfr/base.hpp>

namespace Adagio
{
	class OfflineAnalyser;

	struct AudioFrame
	{
		uint64_t StartSample = 0;
		uint32_t SampleRate = 0;
		uint32_t FrameLength = 0;
		double Timestamp = 0.0;
		double DeltaTime = 0.0;
		kfr::univector<float> Samples;
		const OfflineAnalyser* OfflineAnalyser = nullptr;
	};
}
