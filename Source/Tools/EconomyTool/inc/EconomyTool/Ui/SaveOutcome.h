#pragma once

#include <string>

namespace EconomyTool::Ui {
	// Save methods throw before commit; a committed result may still carry a cleanup warning.
	struct SaveOutcome {
		bool Committed{};
		std::string Warning;
	};
}
