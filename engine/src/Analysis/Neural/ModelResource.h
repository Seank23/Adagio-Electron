#pragma once

#include <span>

namespace Adagio
{
	// Compiles model into executable
	std::span<const unsigned char> LoadModelResource(const wchar_t* name);
}