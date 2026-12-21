#ifndef ACCOUNT_WIDGET_HPP
#define ACCOUNT_WIDGET_HPP

#include "UIElement.hpp"
#include "Account.hpp"

#include "Platform.hpp"

class AccountWidget
{
private:

    char input[16] = {};

    bool editing = false;

public:

    void performImGui(bb::Vector2f position, bb::Vector2f size);
};

#endif // ACCOUNT_WIDGET_HPP