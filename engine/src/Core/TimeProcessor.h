#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace RubberBand
{
	class RubberBandStretcher;
}

namespace Adagio
{
	template<typename T>
	class RingBuffer;

	struct ProcessAudioResult
	{
		double SourceStart = 0.0;
		double SourceEnd = 0.0;
		size_t FramesProduced = 0;
		bool Drained = false;
	};

	class TimeProcessor
	{
	public:
		TimeProcessor();
		~TimeProcessor();

		void Init(int sampleRate, int channels, RingBuffer<float>* buffer, size_t maxFrames = 512);
		void Reset();

		// Audio thread only.
		ProcessAudioResult ProcessAudio(float* output, size_t samplesRequested, bool sourceExhausted);
		void ResetStretcher(size_t sourceFrame);

		void SetSpeed(float speed);
		double GetSpeed() const { return m_PendingSpeed.load(std::memory_order_acquire); }

	private:
		void StartStretch(double speed);
		double GetSourcePosition(double speed) const;

		std::atomic<double> m_PendingSpeed{ 1.0 };
		std::atomic<double> m_AppliedSpeed{ 1.0 };
		std::atomic<bool> m_ResetRequested{ false };

		std::unique_ptr<RubberBand::RubberBandStretcher> m_Stretcher;
		RingBuffer<float>* m_InputBuffer = nullptr;
		int m_Channels = 0;

		std::vector<float> m_InputBufferInterleaved;

		std::vector<std::vector<float>> m_InputChannels;
		std::vector<std::vector<float>> m_OutputChannels;

		std::vector<float*> m_InputPtrs;
		std::vector<float*> m_OutputPtrs;

		size_t m_MaxFramesPerBlock = 0;
		size_t m_OutputCapacityFrames = 0;

		bool m_InStretchMode = false;
		// RubberBand refuses input after its final block, so this holds until a reset.
		bool m_FinalBlockSent = false;

		// Audio thread only. RubberBand takes input in bursts, so while stretching the position is
		// counted from the output, starting at the frame the stretcher was last reset on.
		size_t m_ReadFrame = 0;
		size_t m_AnchorFrame = 0;
		size_t m_OutputSinceAnchor = 0;
		size_t m_OutputToTrim = 0;
	};
}
