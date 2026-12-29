#include "BeatThisNN.h"
#include "ModelResource.h"

#include <algorithm>

namespace Adagio
{
	BeatThisNN::BeatThisNN()
		: BeatThisNN(LoadModelResource(L"BEAT_THIS_SMALL"))
	{}

	BeatThisNN::BeatThisNN(std::span<const unsigned char> modelBytes)
		: m_Model("beats", modelBytes)
	{}

	std::vector<BeatThisNN::Chunk> BeatThisNN::SplitTrack(int numFrames)
	{
		const int step = CHUNK_FRAMES - 2 * OVERLAP_FRAMES;
		std::vector<int> startFrames;

		for (int start = -OVERLAP_FRAMES; start < numFrames - OVERLAP_FRAMES; start += step)
			startFrames.push_back(start);

		if (numFrames > step)
			startFrames.back() = numFrames - (CHUNK_FRAMES - OVERLAP_FRAMES);

		std::vector<Chunk> chunks;
		int ownedFrom = 0;

		for (int frame : startFrames)
		{
			const int start = std::max(frame + OVERLAP_FRAMES, ownedFrom);
			const int end = std::min(frame + CHUNK_FRAMES - OVERLAP_FRAMES, numFrames);
			chunks.push_back({ frame, start, std::max(start, end) });
			ownedFrom = std::max(ownedFrom, end);
		}

		return chunks;
	}

	bool BeatThisNN::RunChunk(std::span<const float> spectrogram, int numFrames, const Chunk& chunk, std::span<float> outLogits, std::stop_token stopToken) const
	{
		if (chunk.OwnedEnd <= chunk.OwnedStart)
			return true;

		const int start = std::max(chunk.Start, 0);
		const int end = std::min(chunk.Start + CHUNK_FRAMES, numFrames);
		const int leftPad = start - chunk.Start;
		const int rightPad = std::max(0, std::min(OVERLAP_FRAMES, chunk.Start + CHUNK_FRAMES - numFrames));
		const int frames = leftPad + (end - start) + rightPad;

		std::vector<float> input((size_t)frames * MEL_BANDS);
		std::copy(spectrogram.begin() + (size_t)start * MEL_BANDS, spectrogram.begin() + (size_t)end * MEL_BANDS, input.begin() + (size_t)leftPad * MEL_BANDS);

		std::vector<float> logits((size_t)frames * 2);
		const int64_t inputShape[] = { frames, MEL_BANDS };
		const int64_t outputShape[] = { frames, 2 };

		if (!m_Model.Run(ONNXPayload(input, inputShape, logits, outputShape, stopToken)))
			return false;

		const size_t ownedCount = (size_t)(chunk.OwnedEnd - chunk.OwnedStart) * 2;
		std::copy_n(logits.begin() + (size_t)(chunk.OwnedStart - chunk.Start) * 2, ownedCount, outLogits.begin() + (size_t)chunk.OwnedStart * 2);

		return true;
	}

	void BeatThisNN::Run(std::span<const float> spectrogram, int numFrames, std::span<float> outLogits) const
	{
		for (const Chunk& chunk : SplitTrack(numFrames))
			RunChunk(spectrogram, numFrames, chunk, outLogits);
	}
}