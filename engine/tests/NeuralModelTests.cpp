// NeuralModel, on the suppressor's network: a wrong file or shape is an error that names the network, and a run can be stopped.
#include "../src/Analysis/Neural/HarmonicNN.h"
#include "../src/Analysis/Neural/ModelResource.h"
#include "../src/Analysis/Neural/NeuralModel.h"

#include <doctest/doctest.h>

#include <cmath>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <thread>
#include <vector>

namespace
{
	using Adagio::HarmonicNN;
	using Adagio::NeuralModel;

	constexpr int FRAMES = 128;
	constexpr size_t VALUES_OUT = (size_t)FRAMES * HarmonicNN::NUM_BINS;
	constexpr int64_t INPUT_SHAPE[] = { FRAMES, HarmonicNN::NUM_BINS, HarmonicNN::NUM_HARMONICS };
	constexpr int64_t OUTPUT_SHAPE[] = { FRAMES, HarmonicNN::NUM_BINS };

	std::vector<float> Features()
	{
		std::vector<float> features(VALUES_OUT * HarmonicNN::NUM_HARMONICS);
		for (size_t i = 0; i < features.size(); i++)
			features[i] = 0.5f + 0.5f * std::sin((float)i * 0.37f);
		return features;
	}

	template<typename Action>
	std::string ErrorFrom(const Action& action)
	{
		try
		{
			action();
		}
		catch (const std::runtime_error& error)
		{
			return error.what();
		}
		return "no error";
	}
}

TEST_CASE("a network's errors name the network")
{
	const std::vector<unsigned char> notAModel(64, 7);
	CHECK(ErrorFrom([&]() { NeuralModel("test", notAModel); }).find("the test network") != std::string::npos);

	const NeuralModel model("test", Adagio::LoadModelResource(L"HARMONICS"));
	const std::vector<float> features = Features();
	std::vector<float> output(VALUES_OUT);
	const int64_t swapped[] = { HarmonicNN::NUM_BINS, FRAMES, HarmonicNN::NUM_HARMONICS };
	Adagio::ONNXPayload payload{ features, swapped, output, OUTPUT_SHAPE };
	CHECK(ErrorFrom([&]() { model.Run(payload); }).find("the test network") != std::string::npos);
}

TEST_CASE("a network gives the same answer on several threads at once")
{
	const NeuralModel model("test", Adagio::LoadModelResource(L"HARMONICS"));
	const std::vector<float> features = Features();
	std::vector<std::vector<float>> outputs(4, std::vector<float>(VALUES_OUT));
	{
		std::vector<std::jthread> threads;
		for (std::vector<float>& output : outputs)
		{
			Adagio::ONNXPayload payload{ features, INPUT_SHAPE, output, OUTPUT_SHAPE };
			threads.emplace_back([&model, payload]() { model.Run(payload); });
		}
	}
	for (const std::vector<float>& output : outputs)
		CHECK(output == outputs[0]);
}

TEST_CASE("a network run that is asked to stop says so instead of failing")
{
	const NeuralModel model("test", Adagio::LoadModelResource(L"HARMONICS"));
	const std::vector<float> features = Features();
	std::vector<float> output(VALUES_OUT);
	std::stop_source stop;
	Adagio::ONNXPayload payload{ features, INPUT_SHAPE, output, OUTPUT_SHAPE, stop.get_token() };
	CHECK(model.Run(payload));
	stop.request_stop();
	CHECK_FALSE(model.Run(payload));
}