#ifndef BLOCK_ATLAS_HPP
#define BLOCK_ATLAS_HPP

#include "Platform.hpp"

#include <optional>
#include <unordered_map>
#include <vector>

#include "AssetManager.hpp"

class BlockAtlas
{
private:

    inline static std::vector<RuntimeID> textureIDs;

    inline static std::unordered_map<RuntimeID, bb::IntRect> uvMap;

    inline static std::unordered_map<RuntimeID, bb::Color> averageColors;

    // optional so construction is deferred to build() — the bb::Texture ctor
    // touches SDL/OpenGL state, which on Android is only valid once
    // ANativeActivity_onCreate has run.
    inline static std::optional<bb::Texture> atlasTexture;

public:

    static void add(RuntimeID textureID);

    static bool build();

    static const bb::Texture& getTexture();

    static const bb::IntRect& getUV(RuntimeID textureID);

    static bb::Color getAverageColor(RuntimeID textureID);
};

#endif // BLOCK_ATLAS_HPP