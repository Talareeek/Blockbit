#include "../include/BlockAtlas.hpp"
#include "../include/AssetManager.hpp"

void BlockAtlas::add(RuntimeID textureID)
{
    textureIDs.push_back(textureID);
}

bool BlockAtlas::build()
{
    if (textureIDs.empty()) return false;

    uint32_t atlasWidth = 0;
    uint32_t atlasHeight = 0;

    for (RuntimeID id : textureIDs)
    {
        const bb::Vector2u size = AssetManager::getGameTexture(id).getSize();

        atlasWidth += size.x;

        if (size.y > atlasHeight) atlasHeight = size.y;
    }

    bb::Image atlasImage({atlasWidth, atlasHeight}, bb::Color::Transparent);

    uint32_t x = 0;

    for (RuntimeID id : textureIDs)
    {
        const bb::Texture& tex = AssetManager::getGameTexture(id);

        const bb::Vector2u size = tex.getSize();

        bb::Image img = tex.copyToImage();

        if (!atlasImage.copy(img, {x, 0}, bb::IntRect({0, 0}, {(int)size.x, (int)size.y})))
            return false;

        uvMap[id] = {{(int)x, 0}, {(int)size.x, (int)size.y}};

        std::uint64_t ar = 0, ag = 0, ab = 0, acount = 0;
        for (std::uint32_t py = 0; py < size.y; ++py)
        {
            for (std::uint32_t px = 0; px < size.x; ++px)
            {
                bb::Color c = img.getPixel({px, py});
                if (c.a == 0) continue;
                ar += c.r;
                ag += c.g;
                ab += c.b;
                ++acount;
            }
        }
        averageColors[id] = acount > 0
            ? bb::Color(static_cast<std::uint8_t>(ar / acount),
                        static_cast<std::uint8_t>(ag / acount),
                        static_cast<std::uint8_t>(ab / acount))
            : bb::Color::Transparent;

        x += size.x;
    }

    if (!atlasTexture.has_value()) atlasTexture.emplace();
    if (!atlasTexture->loadFromImage(atlasImage))
        return false;

    atlasTexture->setSmooth(false);

    return true;
}

const bb::Texture& BlockAtlas::getTexture()
{
    return *atlasTexture;
}

const bb::IntRect& BlockAtlas::getUV(RuntimeID textureID)
{
    return uvMap.at(textureID);
}

bb::Color BlockAtlas::getAverageColor(RuntimeID textureID)
{
    auto it = averageColors.find(textureID);
    if (it == averageColors.end()) return bb::Color::Transparent;
    return it->second;
}