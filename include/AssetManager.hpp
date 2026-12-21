#ifndef ASSET_MANAGER_HPP
#define ASSET_MANAGER_HPP

#include <string>
#include <cstdlib>
#include "Platform.hpp"
#include "Platform.hpp"
#include <unordered_map>
#include "Registry.hpp"

class AssetManager
{
public:

    enum class UITextureID : uint32_t
    {
        Coin,
        Block_Overlay,
        Inventory,
        Hotbar,
        UIBackground,
        Logo,
        Chest,
        Furnace,
        Crafting,
        Upgrade,
        Border
    };

    enum class FontID : uint32_t
    {
        PressStart2P,
        FiraCode
    };

    enum class ShaderID : uint32_t
    {
        Sun,
        Brightness,
        BlockAnimation,
        LightingOverlay
    };

    enum class SoundID : uint32_t
    {
        Click
    };

    enum class MusicID : uint32_t
    {
        Dream // https://opengameart.org/content/mainmenu-music
    };

//private:

    static std::unordered_map<uint32_t, bb::Texture> textures;
    static std::unordered_map<RuntimeID, bb::Texture> game_textures;
    static std::unordered_map<UITextureID, bb::Texture> ui_textures;
    static std::unordered_map<FontID, bb::Font> fonts;
    static std::unordered_map<ShaderID, bb::Shader> shaders;
    static std::unordered_map<SoundID, bb::SoundBuffer> sounds;
    static std::unordered_map<MusicID, bb::Music> musics;

public:    

    //[[deprecated]] static void loadTexture(uint32_t id, const std::string& path);
    static void loadGameTexture(RuntimeID id, const std::string& path);
    static void loadUITexture(UITextureID id, const std::string& path);
    static void loadFont(FontID id, const std::string& path);
    static void loadShader(ShaderID id, const std::string& path);
    static void loadSound(SoundID id, const std::string& path);
    static void loadMusic(MusicID id, const std::string& path);

    //[[deprecated]] static bb::Texture& getTexture(uint32_t id);
    static bb::Texture& getGameTexture(RuntimeID id);
    static bb::Texture& getUITexture(UITextureID id);
    static bb::Font& getFont(FontID id);
    static bb::Shader& getShader(ShaderID id);
    static bb::SoundBuffer& getSound(SoundID id);
    static bb::Music& getMusic(MusicID id);
};

#endif // ASSET_MANAGER_HPP
