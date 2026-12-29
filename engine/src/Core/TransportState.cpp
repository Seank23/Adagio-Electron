#include "TransportState.h"

namespace Adagio
{
	bool HasFile(TransportState state)
	{
		return state == TransportState::Ready
			|| state == TransportState::Playing
			|| state == TransportState::Paused;
	}

	const char* ToString(TransportState state)
	{
		switch (state)
		{
#define ADAGIO_STATE_NAME(cppName, wireName) case TransportState::cppName: return wireName;
			ADAGIO_PROTOCOL_STATES(ADAGIO_STATE_NAME)
#undef ADAGIO_STATE_NAME
		}
		return "unknown";
	}

	bool IsCommandLegal(TransportState state, CommandType command)
	{
		switch (command)
		{
		// Always available: they either cost nothing or are how the host talks to us.
		case CommandType::SetVolume:
		case CommandType::Shutdown:
		case CommandType::Status:
		case CommandType::GetAnalysisSchema:
		case CommandType::SetAnalysisSetting:
			return true;

		case CommandType::Load:
		case CommandType::SetEngineParams:
		case CommandType::SwitchPipeline:
		case CommandType::RestorePipelineDefaults:
			return state != TransportState::Loading;

		case CommandType::Pause:
			return state == TransportState::Playing || state == TransportState::Paused;

		case CommandType::Play:
		case CommandType::Stop:
		case CommandType::Clear:
		case CommandType::Seek:
		case CommandType::SetSpeed:
		case CommandType::AnalyseFrame:
		case CommandType::GetWaveform:
		case CommandType::GetBeats:
		case CommandType::SetBeatHints:
			return HasFile(state);
		case CommandType::StepFrame:
			return state == TransportState::Ready || state == TransportState::Paused;
		case CommandType::ResetAnalysis:
			return state == TransportState::Ready || state == TransportState::Playing || state == TransportState::Paused;
		}
		return false;
	}

	TransportState NextState(TransportState state, CommandType command)
	{
		switch (command)
		{
		case CommandType::Load:
			return TransportState::Loading;
		case CommandType::Play:
			return TransportState::Playing;
		case CommandType::Pause:
			return TransportState::Paused;
		case CommandType::Stop:
			return TransportState::Ready;
		case CommandType::Clear:
			return TransportState::Empty;

		// Seek, speed, volume, analysis, status and shutdown never move the transport.
		default:
			return state;
		}
	}

	const char* RejectionReason(TransportState state, CommandType command)
	{
		if (command == CommandType::Load && state == TransportState::Loading)
			return "A file is already loading.";
		if (state == TransportState::Loading)
			return "The engine is loading a file.";
		if (state == TransportState::Empty)
			return "No audio file is loaded.";
		if (command == CommandType::Pause)
			return "Nothing is playing.";
		if (command == CommandType::StepFrame && state == TransportState::Playing)
			return "Pause before stepping.";
		return "The command is not valid in this state.";
	}
}
