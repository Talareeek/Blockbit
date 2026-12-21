#ifndef JUKEBOX_HPP
#define JUKEBOX_HPP

#include "Platform.hpp"

#include <vector>

#include "AssetManager.hpp"

class Jukebox
{
private:

    std::optional<bb::Music> music;
    std::vector<bb::Sound> sounds;

    void updateSounds();

public:

    void setMusic(bb::Music& music);
    void setMusic(AssetManager::MusicID music_id);

    void playMusic(bb::Music& music);
    void playMusic(AssetManager::MusicID music_id);

    void playMusic();
    void pauseMusic();
    void stopMusic();

    bool playingMusic();
    
    void playSound(bb::Sound sound);
    void playSound(AssetManager::SoundID sound_id);

    void setMusicVolume(float volume);
    void setSoundsVolume(float volume);

    void reset();
};

#endif // JUKEBOX_HPP