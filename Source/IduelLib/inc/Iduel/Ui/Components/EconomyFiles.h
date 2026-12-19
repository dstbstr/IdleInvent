#pragma once
#include "GE/Economy/Economy.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>

namespace Iduel::IduelUi::Components {
	class EconomyFiles {
	public:
		EconomyFiles();

		std::optional<std::string> GetError() const { return m_Error; }
		void Refresh() { m_RefreshEconomies = true; }

		bool RenderControls(const char* label, GE::Economy& economy, bool readOnly);

	private:
		std::map<size_t, std::string> m_SavedEconomies;
		std::filesystem::path m_EconPath;
		std::optional<size_t> m_CurrentEconomyId;
		std::optional<std::string> m_Error;
		bool m_RefreshEconomies{ true };
	};
}