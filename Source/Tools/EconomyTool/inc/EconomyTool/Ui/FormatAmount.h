#pragma once

#include <array>
#include <cmath>
#include <format>
#include <string>

namespace EconomyTool::Ui {
	inline std::string FormatAmount(double value) {
		if(!std::isfinite(value) || std::abs(value) >= 1e15) return std::format("{:.3g}", value);
		constexpr std::array suffixes{"", "K", "M", "B", "T"};
		size_t suffix = 0;
		while(std::abs(value) >= 999.995 && suffix + 1 < suffixes.size()) {
			value /= 1000;
			++suffix;
		}
		if(value != 0 && std::abs(value) < 0.01) return std::format("{:.3g}", value);
		auto text = std::format("{:.2f}", value == 0 ? 0 : value);
		while(text.back() == '0') text.pop_back();
		if(text.back() == '.') text.pop_back();
		return text + suffixes[suffix];
	}
}
