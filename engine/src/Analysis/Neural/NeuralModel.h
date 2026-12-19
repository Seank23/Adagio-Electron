#pragma once

#include <cstdint>
#include <memory>
#include <span>
#include <stop_token>
#include <string>

namespace Adagio
{
	struct ONNXPayload
	{
		std::span<const float> Input;
		std::span<const int64_t> InputShape;
		std::span<const float> Output;
		std::span<const int64_t> OutputShape;
		std::stop_token StopToken = {};
	};

	class NeuralModel
	{
	public:
		NeuralModel(std::string name, std::span<const unsigned char> modelFile);
		~NeuralModel();

		bool Run(ONNXPayload payload) const;

	private:
		struct ONNXSession;

		std::string m_Name;
		std::unique_ptr<ONNXSession> m_Session;
	};
}