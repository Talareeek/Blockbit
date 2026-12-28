#ifndef WEATHER_SYSTEM_HPP
#define WEATHER_SYSTEM_HPP

#include <cstdint>

class ServerWorld;

extern void WeatherSystem(ServerWorld& world, float dt, uint64_t tick);

#endif // WEATHER_SYSTEM_HPP
