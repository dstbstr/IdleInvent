#pragma once

#include <EconomyEditor/Editor.h>
#include <Rpc/Server.h>

#include <filesystem>
#include <optional>
#include <string_view>

namespace EconomyHeadless {
	class Session {
	public:
		bool Register(Rpc::Server& server);

	private:
		Rpc::Result Handle(std::string_view method, const Rpc::Json& params);
		std::optional<EconomyEditor::Editor> m_Editor;
		std::optional<std::filesystem::path> m_Path;
		bool m_UnsavedNew{false};
	};
}
