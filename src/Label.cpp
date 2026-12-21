#include "../include/Label.hpp"
#include "../include/AssetManager.hpp"
#include "../include/GameCommon.hpp"

void Label::setText(const std::string& text)
{
    this->text = text;
}

const std::string& Label::getText() const
{
    return this->text;
}

void Label::setColor(const bb::Color& color)
{
    this->color = color;
}

const bb::Color& Label::getColor() const
{
    return this->color;
}

void Label::handleEvent(const bb::Event& event)
{
    
}

void Label::update(float dt)
{
    
}

void Label::render(bb::RenderWindow& window)
{
    bb::Text text(AssetManager::getFont(AssetManager::FontID::FiraCode),
                  this->text, static_cast<unsigned int>(size.y));
    text.setPosition(position);
    text.setFillColor(bb::Color::White);
    window.draw(text);
}

void WLabel::setText(const std::wstring& text)
{
    this->text = text;
}

const std::wstring& WLabel::getText() const
{
    return this->text;
}

void WLabel::setColor(const bb::Color& color)
{
    this->color = color;
}

const bb::Color& WLabel::getColor() const
{
    return this->color;
}

void WLabel::handleEvent(const bb::Event& event)
{
    
}

void WLabel::update(float dt)
{
    
}

void WLabel::render(bb::RenderWindow& window)
{
    bb::Text text(AssetManager::getFont(AssetManager::FontID::FiraCode),
                  wstringToString(this->text), static_cast<unsigned int>(size.y));
    text.setPosition(position);
    text.setFillColor(bb::Color::White);
    window.draw(text);
}