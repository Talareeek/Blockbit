#include "../include/Account.hpp"
#include "../include/GameCommon.hpp"
#include <stdexcept>

std::string Account::username = [] {
    const auto username = getSystemUsername();
    if (!username)
        throw std::runtime_error("Blockbit couldn't get a system username");
    return *username;
}();
