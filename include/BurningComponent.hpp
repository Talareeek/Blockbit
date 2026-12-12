#ifndef BURNING_COMPONENT_HPP
#define BURNING_COMPONENT_HPP

#include "Component.hpp"

struct BurningComponent : public Component
{
    bool burning;

    float remaining_burn_time;

    static constexpr float MAX_BURNING_TIME = 8.0f;
    
};

#endif // BURNING_COMPONENT_HPP
