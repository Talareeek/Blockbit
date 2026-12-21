#include "../include/HealthBar.hpp"

HealthBar::HealthBar(HealthComponent* health) : UIElement({0.0f, 0.0f}, {0.0f, 0.0f}), health(health)
{

}

void HealthBar::handleEvent(const bb::Event& event)
{

}

void HealthBar::update(float dt)
{
    
}

void HealthBar::render(bb::RenderWindow& window)
{
    if(!health) return;

    position = {
        window.getSize().x * 0.05f,
        window.getSize().y * 0.05f
    };

    size = {
        window.getSize().x * 0.2f,
        window.getSize().y * 0.03f
    };

    float hp = static_cast<float>(health->health);
    float maxHp = static_cast<float>(health->max_health);

    if (maxHp <= 0.f) maxHp = 1.f;

    float ratio = hp / maxHp;
    ratio = std::max(0.f, std::min(ratio, 1.f));

    float padding = size.y * 0.05f;

    bb::RectangleShape background(size);
    background.setPosition(position);
    background.setFillColor(bb::Color(72, 72, 72, 128));
    background.setOutlineColor(bb::Color(72, 72, 72));
    background.setOutlineThickness(padding);
    window.draw(background);

    bb::Vector2f innerSize = {
        size.x - 2.f * padding,
        size.y - 2.f * padding
    };

    bb::RectangleShape bar(innerSize);
    bar.setPosition(position + bb::Vector2f(padding, padding));

    bar.setSize({ innerSize.x * ratio, innerSize.y });

    bar.setFillColor(bb::Color::Red);
    window.draw(bar);
}

void HealthBar::setHealth(HealthComponent* health)
{
    this->health = health;
}