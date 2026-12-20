#include <Rpc/Server.h>

#include <istream>
#include <ostream>
#include <utility>

namespace {
	using namespace Rpc;

	Json ErrorResponse(const Json& id, const Error& error) {
		Json body = {{"code", error.Code}, {"message", error.Message}};
		if(error.Data) body["data"] = *error.Data;
		return {{"jsonrpc", "2.0"}, {"id", id}, {"error", std::move(body)}};
	}

	Error ProtocolError(int code, std::string message) {
		return Error{.Code = code, .Message = std::move(message), .Data = std::nullopt};
	}
}

namespace Rpc {
	bool Server::Register(std::string method, Handler handler) {
		if(method.empty() || method.starts_with("rpc.") || !handler) return false;
		return m_Handlers.emplace(std::move(method), std::move(handler)).second;
	}

	std::optional<Json> Server::HandleRequest(const Json& request) const {
		auto invalid = [&] { return ErrorResponse(nullptr, ProtocolError(-32600, "Invalid Request")); };
		if(!request.is_object() || !request.contains("jsonrpc") || request["jsonrpc"] != "2.0"
			|| !request.contains("method") || !request["method"].is_string()) return invalid();
		if(request.contains("id") && !request["id"].is_null() && !request["id"].is_string() && !request["id"].is_number()) return invalid();
		if(request.contains("params") && !request["params"].is_object() && !request["params"].is_array()) return invalid();

		auto notification = !request.contains("id");
		Json id = notification ? Json(nullptr) : request["id"];
		auto method = request["method"].get<std::string>();
		auto it = m_Handlers.find(method);
		if(it == m_Handlers.end()) {
			if(notification) return std::nullopt;
			return ErrorResponse(id, ProtocolError(-32601, "Method not found"));
		}

		Json params = request.contains("params") ? request["params"] : Json::object();
		auto result = it->second(params);
		if(notification) return std::nullopt;
		if(!result) return ErrorResponse(id, result.error());
		return Json{{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(*result)}};
	}

	std::optional<Json> Server::Handle(std::string_view message) const {
		Json request;
		try {
			request = Json::parse(message.begin(), message.end(), nullptr, false);
		} catch(const Json::out_of_range&) {
			return ErrorResponse(nullptr, ProtocolError(-32700, "Parse error"));
		}
		if(request.is_discarded()) return ErrorResponse(nullptr, ProtocolError(-32700, "Parse error"));
		if(!request.is_array()) return HandleRequest(request);
		if(request.empty()) return ErrorResponse(nullptr, ProtocolError(-32600, "Invalid Request"));
		Json responses = Json::array();
		for(const auto& item : request) {
			if(auto response = HandleRequest(item)) responses.push_back(std::move(*response));
		}
		if(responses.empty()) return std::nullopt;
		return responses;
	}

	std::expected<void, std::string> Server::Run(std::istream& input, std::ostream& output) const {
		std::string line;
		while(std::getline(input, line)) {
			if(auto response = Handle(line)) {
				output << response->dump() << '\n' << std::flush;
				if(!output) return std::unexpected("Failed to write RPC response");
			}
		}
		if(input.bad() || (input.fail() && !input.eof())) return std::unexpected("Failed to read RPC request");
		return {};
	}
}
