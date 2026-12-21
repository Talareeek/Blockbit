#ifndef INPUT_MANAGER_HPP
#define INPUT_MANAGER_HPP

#include "Platform.hpp"
#include <unordered_map>
#include <chrono>

class InputManager
{
private:

    static std::unordered_map<bb::Keyboard::Key, std::chrono::steady_clock::time_point> lazyKeysLastPressedTime;

public:

    constexpr static std::chrono::milliseconds LAZY_KEY_COOLDOWN{200};

    static bool isLazyKeyPressed(bb::Keyboard::Key key);

    static bool isKeyPressed(bb::Keyboard::Key key);
};

#endif // INPUT_MANAGER_HPP