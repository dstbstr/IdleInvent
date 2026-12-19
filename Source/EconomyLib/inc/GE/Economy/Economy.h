#pragma once

#include "GE/Economy/Generator.h"

#include <string>
#include <vector>

namespace GE {
	struct Economy {
		std::string Name{};
		std::vector<Generator> Generators{};
	};
}
