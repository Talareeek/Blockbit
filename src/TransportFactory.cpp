#include "../include/TransportFactory.hpp"
#include "../include/DataChannelTransport.hpp"
std::unique_ptr<ServerTransport> makeServerTransport(uint16_t port) {
  return std::make_unique<DataChannelServerTransport>(port);
}
#ifndef HEADLESS_BUILD
std::unique_ptr<ClientTransport> makeClientTransport() {
  return std::make_unique<DataChannelClientTransport>();
}
#endif
