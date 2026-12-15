#ifndef TRANSPORT_FACTORY_HPP
#define TRANSPORT_FACTORY_HPP

#include "ServerTransport.hpp"
#include "ClientTransport.hpp"

#include <cstdint>
#include <memory>

std::unique_ptr<ServerTransport> makeServerTransport(uint16_t port);

#ifndef HEADLESS_BUILD
// Client-side factory is only linked into the Blockbit (client) executable.
// Headless/dedicated server never opens an outbound connection.
std::unique_ptr<ClientTransport> makeClientTransport();
#endif

#endif // TRANSPORT_FACTORY_HPP
