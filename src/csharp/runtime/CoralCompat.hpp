#pragma once

// Coral.Native relies on its PCH (CoralPCH.hpp) for standard and HostFXR
// headers, but our presets disable precompiled headers. Force-include this shim
// into Coral.Native translation units so the fetched upstream sources compile.

#include <iostream>

#include <cstring>
#include <string>

#include <vector>
#include <array>
#include <unordered_map>
#include <unordered_set>
#include <map>
#include <optional>
#include <set>

#ifdef _WIN32
	#ifndef NOMINMAX
		#define NOMINMAX
	#endif
	#include <Windows.h>
#endif

#include <filesystem>

#include <functional>

#include <utility>

// HostFXR / CoreCLR
#include <nethost.h>
#include <coreclr_delegates.h>
#include <hostfxr.h>
