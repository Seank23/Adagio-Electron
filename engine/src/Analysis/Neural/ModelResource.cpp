#include "ModelResource.h"

#include <stdexcept>
#include <windows.h>

namespace Adagio
{
	std::span<const unsigned char> LoadModelResource(const wchar_t* name)
	{
		HMODULE module = GetModuleHandleW(nullptr);
		HRSRC resourceInfo = FindResourceW(module, name, MAKEINTRESOURCEW(10));
		if (!resourceInfo)
			throw std::runtime_error("This executable was built without the network it needs (see ModelResources.cmake)");

		HGLOBAL loadedResource = LoadResource(module, resourceInfo);
		const void* bytes = loadedResource ? LockResource(loadedResource) : nullptr;
		if (!bytes)
			throw std::runtime_error("A network in the executable could not be loaded");

		return { static_cast<const unsigned char*>(bytes), (size_t)SizeofResource(module, resourceInfo) };
	}
}