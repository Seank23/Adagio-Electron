#pragma once
// The fixture export.py writes, engine/tests/data/beat-this-small.fixture.bin: a synthetic drum loop (4/4 at 112 BPM),
// its spectrogram and PyTorch's logits for it, and the beats dbn.py found in them. Read once, shared by the beat tests.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace BeatFixture
{
	struct Data
	{
		int ShortFrames = 0;
		int Frames = 0;
		std::vector<float> ShortAudio;       // the loop's first 3 s, at 22,050 Hz
		std::vector<float> ShortSpect;       // their spectrogram, [frame][band]
		std::vector<float> Spect;            // the whole 36 s loop's, [frame][band]
		std::vector<float> Logits;           // PyTorch's answer for it, [frame][beat, downbeat]
		int BeatsPerBar = 0;                 // what dbn.py found in those logits
		std::vector<int> BeatFrames;
		std::vector<int> BeatNumbers;
	};

	class Reader
	{
	public:
		explicit Reader(std::vector<unsigned char> bytes) : m_Bytes(std::move(bytes)) {}

		template<typename T>
		std::vector<T> Take(size_t count)
		{
			REQUIRE_MESSAGE(m_Offset + count * sizeof(T) <= m_Bytes.size(), "the fixture is shorter than its header says");
			std::vector<T> values(count);
			std::memcpy(values.data(), m_Bytes.data() + m_Offset, count * sizeof(T));
			m_Offset += count * sizeof(T);
			return values;
		}

		uint32_t TakeUint() { return Take<uint32_t>(1)[0]; }
		bool AtEnd() const { return m_Offset == m_Bytes.size(); }

	private:
		std::vector<unsigned char> m_Bytes;
		size_t m_Offset = 0;
	};

	inline Data Load()
	{
		const std::string path = std::string(ADAGIO_TEST_DATA_DIR) + "/beat-this-small.fixture.bin";
		std::ifstream file(path, std::ios::binary);
		REQUIRE_MESSAGE(file.good(), "can't open " << path << ": run export.py first");
		Reader reader({ std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>() });

		const std::vector<char> magic = reader.Take<char>(4);
		REQUIRE_MESSAGE(std::string(magic.begin(), magic.end()) == "ABF1", "not a beat fixture");
		REQUIRE(reader.TakeUint() == 1);
		Data data;
		const size_t shortSamples = reader.TakeUint();
		data.ShortFrames = (int)reader.TakeUint();
		data.Frames = (int)reader.TakeUint();
		data.ShortAudio = reader.Take<float>(shortSamples);
		data.ShortSpect = reader.Take<float>((size_t)data.ShortFrames * 128);
		data.Spect = reader.Take<float>((size_t)data.Frames * 128);
		data.Logits = reader.Take<float>((size_t)data.Frames * 2);
		data.BeatsPerBar = (int)reader.TakeUint();
		const size_t numBeats = reader.TakeUint();
		data.BeatFrames = reader.Take<int32_t>(numBeats);
		data.BeatNumbers = reader.Take<int32_t>(numBeats);
		REQUIRE(reader.AtEnd());
		return data;
	}

	inline const Data& Get()
	{
		static const Data data = Load();
		return data;
	}
}