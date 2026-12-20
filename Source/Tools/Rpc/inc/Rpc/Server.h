#pragma once

#include <nlohmann/json.hpp>

#include <expected>
#include <functional>
#include <iosfwd>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace Rpc {
	using Json = nlohmann::json;

	struct Error {
		int Code;
		std::string Message;
		std::optional<Json> Data;
	};

	using Result = std::expected<Json, Error>;
	using Handler = std::function<Result(const Json& params)>;

	class Server {
	public:
		// Returns false for empty, reserved, duplicate, or handlerless methods.
		bool Register(std::string method, Handler handler);
		// No response is returned for notifications; absent params are passed as an empty object.
		// Handlers report expected failures through Result; unexpected exceptions propagate.
		std::optional<Json> Handle(std::string_view message) const;
		// Processes one JSON message per line, flushing each response. EOF ends the session.
		std::expected<void, std::string> Run(std::istream& input, std::ostream& output) const;

	private:
		std::optional<Json> HandleRequest(const Json& request) const;
		std::map<std::string, Handler, std::less<>> m_Handlers;
	};
}
