#include "NeuralModel.h"

#include <onnxruntime_cxx_api.h>

#include <stdexcept>
#include <windows.h>

namespace Adagio
{
	namespace
	{
		Ort::Env& Runtime()
		{
			static Ort::Env env = []()
				{
					SetEnvironmentVariableW(L"ORT_DISABLE_TELEMETRY", L"1");
					return Ort::Env(ORT_LOGGING_LEVEL_WARNING, "Adagio");
				}();
			return env;
		}

		Ort::SessionOptions Options()
		{
			Ort::SessionOptions options;
			options.SetIntraOpNumThreads(1);
			options.SetInterOpNumThreads(1);
			options.SetExecutionMode(ORT_SEQUENTIAL);
			options.SetGraphOptimizationLevel(ORT_ENABLE_ALL);
			options.DisableCpuMemArena();
			return options;
		}
	}

	struct NeuralModel::ONNXSession
	{
		explicit ONNXSession(std::span<const unsigned char> modelFile)
			: Handle(Runtime(), modelFile.data(), modelFile.size(), Options())
		{
			if (Handle.GetInputCount() != 1 || Handle.GetOutputCount() != 1)
				throw std::runtime_error("Expected one input and one output");
			Ort::AllocatorWithDefaultOptions allocator;
			InputName = Handle.GetInputNameAllocated(0, allocator).get();
			OutputName = Handle.GetOutputNameAllocated(0, allocator).get();
		}

		mutable Ort::Session Handle;
		std::string InputName;
		std::string OutputName;
	};

	NeuralModel::NeuralModel(std::string name, std::span<const unsigned char> modelFile)
		: m_Name(std::move(name))
	{
		try
		{
			m_Session = std::make_unique<ONNXSession>(modelFile);
		}
		catch (const std::exception& error)
		{
			throw std::runtime_error("Can't load the " + m_Name + " network: " + error.what());
		}
	}

	NeuralModel::~NeuralModel() = default;

	bool NeuralModel::Run(ONNXPayload payload) const
	{
		Ort::RunOptions options;
		const std::stop_callback onexitStop(payload.StopToken, [&options]() { options.SetTerminate(); });

		try
		{
			const Ort::MemoryInfo memory = Ort::MemoryInfo::CreateCpu(OrtDeviceAllocator, OrtMemTypeCPU);
			const Ort::Value inputTensor = Ort::Value::CreateTensor<float>(memory, const_cast<float*>(payload.Input.data()), payload.Input.size(), payload.InputShape.data(), payload.InputShape.size());
			Ort::Value outputTensor = Ort::Value::CreateTensor<float>(memory, const_cast<float*>(payload.Output.data()), payload.Output.size(), payload.OutputShape.data(), payload.OutputShape.size());
			const char* inputName = m_Session->InputName.c_str();
			const char* outputName = m_Session->OutputName.c_str();
			m_Session->Handle.Run(options, &inputName, &inputTensor, 1, &outputName, &outputTensor, 1);
		}
		catch (const Ort::Exception& error)
		{
			if (payload.StopToken.stop_requested())
				return false;
			throw std::runtime_error("Can't run the " + m_Name + " network: " + error.what());
		}

		return true;
	}
}