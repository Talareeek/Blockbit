#include "../include/AssetManager.hpp"

#include <iostream>

std::unordered_map<uint32_t, bb::Texture> AssetManager::textures;
std::unordered_map<RuntimeID, bb::Texture> AssetManager::game_textures;
std::unordered_map<AssetManager::UITextureID, bb::Texture> AssetManager::ui_textures;
std::unordered_map<AssetManager::FontID, bb::Font> AssetManager::fonts;
std::unordered_map<AssetManager::ShaderID, bb::Shader> AssetManager::shaders;
std::unordered_map<AssetManager::SoundID, bb::SoundBuffer> AssetManager::sounds;
std::unordered_map<AssetManager::MusicID, bb::Music> AssetManager::musics;

/*void AssetManager::loadTexture(uint32_t id, const std::string& path)
{
    bb::Texture texture;
    if(!texture.loadFromFile(path)) throw std::runtime_error(std::string("AssetManager:\n") + "Failed to load texture: " + path);
    
    textures[id] = std::move(texture);
}*/

void AssetManager::loadFont(AssetManager::FontID id, const std::string& path)
{
    bb::Font font;
    if(!font.openFromFile(path)) throw std::runtime_error(std::string("AssetManager:\n") + "Failed to load font: " + path);

    fonts[id] = std::move(font);
}

void AssetManager::loadShader(AssetManager::ShaderID id, const std::string& path)
{
    bb::Shader shader;
    if(!shader.loadFromFile(path, bb::Shader::Type::Fragment))
    {
#ifdef __ANDROID__
        // GLES 1 has no GLSL shader support — every Shader::loadFromFile
        // returns false. Log and
        // continue; render paths that call getShader() will throw later and
        // we handle those at the call sites rather than aborting startup.
        std::cerr << "[AssetManager] shader skipped (no GLES1 shader support): " << path << '\n';
        // Install the empty, uninitialized shader anyway so that later
        // getShader(id) lookups don't throw. Render paths that call
        // setUniform/draw on the empty shader turn into GL no-ops rather
        // than hard aborts.
        shaders[id] = std::move(shader);
        return;
#else
        throw std::runtime_error(std::string("AssetManager:\n") + "Failed to load shader: " + path);
#endif
    }

    shaders[id] = std::move(shader);
}

void AssetManager::loadSound(AssetManager::SoundID id, const std::string& path)
{
    bb::SoundBuffer sound;
    if(!sound.loadFromFile(path)) throw std::runtime_error(std::string("AssetManager:\n") + "Failed to load sound: " + path);

    sounds[id] = std::move(sound);
}

void AssetManager::loadMusic(AssetManager::MusicID id, const std::string& path)
{
    bb::Music music;
    if(!music.openFromFile(path)) throw std::runtime_error(std::string("AssetManager:\n") + "Failed to load music: " + path);

    musics[id] = std::move(music);
}

bb::Font& AssetManager::getFont(AssetManager::FontID id)
{
    if(fonts.find(id) == fonts.end()) throw std::runtime_error(std::string("AssetManager:\n") + "Font not found: " + std::to_string(static_cast<uint32_t>(id)));
    return fonts.at(id);
}

bb::Shader& AssetManager::getShader(AssetManager::ShaderID id)
{
    if(shaders.find(id) == shaders.end()) throw std::runtime_error(std::string("AssetManager:\n") + "Shader not found: " + std::to_string(static_cast<uint32_t>(id)));
    return shaders.at(id);
}

bb::SoundBuffer& AssetManager::getSound(AssetManager::SoundID id)
{
    if(sounds.find(id) == sounds.end()) throw std::runtime_error(std::string("AssetManager:\n") + "Sound not found: " + std::to_string(static_cast<uint32_t>(id)));
    return sounds.at(id);
}

bb::Music& AssetManager::getMusic(AssetManager::MusicID id)
{
    if(musics.find(id) == musics.end()) throw std::runtime_error(std::string("AssetManager:\n") + "Music not found: " + std::to_string(static_cast<uint32_t>(id)));
    return musics.at(id);
}

void AssetManager::loadGameTexture(RuntimeID id, const std::string& path)
{
    bb::Texture texture;
    if(!texture.loadFromFile(path)) throw std::runtime_error(std::string("AssetManager:\n") + "Failed to load game texture: " + path);
    
    game_textures[id] = std::move(texture);
}

void AssetManager::loadUITexture(AssetManager::UITextureID id, const std::string& path)
{
    bb::Texture texture;
    if(!texture.loadFromFile(path)) throw std::runtime_error(std::string("AssetManager:\n") + "Failed to load UI texture: " + path);
    
    ui_textures[id] = std::move(texture);
}

bb::Texture& AssetManager::getGameTexture(RuntimeID id)
{
    if(game_textures.find(id) == game_textures.end()) throw std::runtime_error(std::string("AssetManager:\n") + "Game texture not found: " + std::to_string(static_cast<uint32_t>(id)));
    return game_textures.at(id);
}

bb::Texture& AssetManager::getUITexture(AssetManager::UITextureID id)
{
    if(ui_textures.find(id) == ui_textures.end()) throw std::runtime_error(std::string("AssetManager:\n") + "UI texture not found: " + std::to_string(static_cast<uint32_t>(id)));
    return ui_textures.at(id);
}
