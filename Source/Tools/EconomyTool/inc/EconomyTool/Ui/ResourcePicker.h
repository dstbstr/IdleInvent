#pragma once

#include <GE/Economy/Economy.h>

#include <set>
#include <string>

namespace EconomyTool::Ui {
	std::set<std::string> EconomyResources(const GE::Economy& economy);
	bool ResourcePicker(const char* label, std::string& value, const std::set<std::string>& resources, bool allowEmpty = false);
}
