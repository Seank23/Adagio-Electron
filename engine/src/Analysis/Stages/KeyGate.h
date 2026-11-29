#pragma once
#include "../AnalysisStage.h"
#include "../AnalysisPipeline.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>

namespace Adagio
{
	struct KeyGateSettings
	{
		float OUT_OF_KEY_HOLD = 0.3f;
		int ADJACENT_KEYS = 0;

		NLOHMANN_DEFINE_TYPE_INTRUSIVE_WITH_DEFAULT(KeyGateSettings, OUT_OF_KEY_HOLD, ADJACENT_KEYS)
	};

	class KeyGate : public ConfigurableStage<KeyGateSettings>
	{
	private:
		static constexpr int FIFTH_SEMITONES = 7;
		static constexpr double HOLD_TOLERANCE = 1e-6;

	public:
		static constexpr std::string_view Name = "KeyGate";
		std::string_view GetStageName() const override { return Name; }

		virtual void Execute(AnalysisContext* context) override
		{
			PersistentData& persistent = *context->PersistentData;
			const bool continuous = IsContinuous(context);
			persistent.GateTimestamp = context->Frame.Timestamp;

			std::map<int, double> sounding;
			for (const Note& note : context->Notes)
			{
				const auto held = persistent.GateHeldSeconds.find(note.Midi);
				const double before = continuous && held != persistent.GateHeldSeconds.end() ? held->second : 0.0;
				sounding[note.Midi] = before + context->Frame.DeltaTime;
			}
			persistent.GateHeldSeconds = std::move(sounding);

			const KeySignature& key = context->PredictedKey;
			if (key.Name.empty())
				return;

			const std::array<bool, 12> allowed = AllowedClasses(key.Scale, m_Settings.ADJACENT_KEYS);
			const double hold = (double)m_Settings.OUT_OF_KEY_HOLD - HOLD_TOLERANCE;
			std::erase_if(context->Notes, [&](const Note& note)
			{
				return !allowed[PitchClass(note.Midi)] && persistent.GateHeldSeconds.at(note.Midi) < hold;
			});
		}

		virtual AnalysisStageType GetType() const override
		{
			return AnalysisStageType::Processor;
		}

		static std::array<bool, 12> AllowedClasses(const std::array<int, 7>& scale, int adjacentKeys)
		{
			std::array<bool, 12> allowed{};
			for (int step = -adjacentKeys; step <= adjacentKeys; step++)
			{
				for (int noteClass : scale)
					allowed[PitchClass(noteClass + step * FIFTH_SEMITONES)] = true;
			}
			return allowed;
		}

	protected:
		virtual nlohmann::json BuildSettingsSchema() const override
		{
			return nlohmann::json::parse(R"({
				"OUT_OF_KEY_HOLD": {
					"name": "Out-of-Key Hold",
					"type": "float",
					"unit": "s",
					"min": 0.0,
					"max": 2.0
				},
				"ADJACENT_KEYS": {
					"name": "Adjacent Keys",
					"type": "int",
					"min": 0,
					"max": 3
				}
			})");
		}

	private:
		static int PitchClass(int midi)
		{
			return ((midi % 12) + 12) % 12;
		}

		static bool IsContinuous(const AnalysisContext* context)
		{
			const double elapsed = std::abs(context->Frame.Timestamp - context->PersistentData->GateTimestamp);
			const double frameSeconds = context->Frame.FrameLength / (double)context->Frame.SampleRate;
			return elapsed < frameSeconds;
		}
	};
}
