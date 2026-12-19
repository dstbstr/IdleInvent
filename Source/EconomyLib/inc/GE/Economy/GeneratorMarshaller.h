#pragma once

#include "GE/Economy/Economy.h"

#include <iosfwd>

namespace GE {
	void SerializeGenerators(const Economy& economy, std::ostream& os);
	Economy DeserializeGenerators(std::istream& is);
}