#include "../include/InputManager.hpp"

std::unordered_map<bb::Keyboard::Key, std::chrono::steady_clock::time_point> InputManager::lazyKeysLastPressedTime;

bool InputManager::isLazyKeyPressed(bb::Keyboard::Key key)
{
    if (!bb::Keyboard::isKeyPressed(key))
        return false;
    
    auto it = lazyKeysLastPressedTime.find(key);
    std::chrono::steady_clock::time_point currentTime = std::chrono::steady_clock::now();
    
    if (it == lazyKeysLastPressedTime.end())
    {
        lazyKeysLastPressedTime[key] = currentTime;
        return true;
    }
    
    std::chrono::milliseconds timeSinceLastPress = 
        std::chrono::duration_cast<std::chrono::milliseconds>(currentTime - it->second);
    
    if (timeSinceLastPress >= LAZY_KEY_COOLDOWN)
    {
        it->second = currentTime;
        return true;
    }
    
    return false;
}

bool InputManager::isKeyPressed(bb::Keyboard::Key key)
{
    return bb::Keyboard::isKeyPressed(key);
}