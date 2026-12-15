#include "../include/TransportFactory.hpp"

#include "../include/GnsServerTransport.hpp"
#ifndef HEADLESS_BUILD
#include "../include/GnsClientTransport.hpp"
#endif

std::unique_ptr<ServerTransport> makeServerTransport(uint16_t port)
{
    return std::make_unique<GnsServerTransport>(port);
}

#ifndef HEADLESS_BUILD
std::unique_ptr<ClientTransport> makeClientTransport()
{
    return std::make_unique<GnsClientTransport>();
}
#endif
