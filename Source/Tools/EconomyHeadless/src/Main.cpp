#include <EconomyHeadless/Session.h>
#include <Rpc/Server.h>

#include <iostream>

int main() {
	Rpc::Server server;
	EconomyHeadless::Session session;
	if(!session.Register(server)) {
		std::cerr << "Failed to register economy RPC methods\n";
		return 1;
	}
	if(auto result = server.Run(std::cin, std::cout); !result) {
		std::cerr << result.error() << '\n';
		return 1;
	}
	return 0;
}
