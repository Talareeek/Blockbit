#define MINIAUDIO_IMPLEMENTATION
#include <miniaudio.h>

#include "../include/Platform.hpp"

#include <stdexcept>
#include <utility>

namespace bb
{

namespace
{
    ma_engine& audioEngine()
    {
        static ma_engine engine;
        static const ma_result initialized = ma_engine_init(nullptr, &engine);
        if(initialized != MA_SUCCESS)
            throw std::runtime_error("miniaudio failed to initialize the audio engine");
        return engine;
    }

    SoundSource::Status soundStatus(const ma_sound* sound, bool initialized)
    {
        if(!initialized || !ma_sound_is_playing(sound))
            return SoundSource::Status::Stopped;
        return SoundSource::Status::Playing;
    }
}

bool SoundBuffer::loadFromFile(const std::string& path)
{
    ma_decoder decoder{};
    const ma_result result = ma_decoder_init_file(path.c_str(), nullptr, &decoder);
    if(result != MA_SUCCESS) return false;
    ma_decoder_uninit(&decoder);
    this->path = path;
    return true;
}

struct Music::Data
{
    ma_sound sound{};
    bool initialized = false;
    bool looping = true;
    float volume = 100.0f;
    ~Data()
    {
        if(initialized) ma_sound_uninit(&sound);
    }
};

Music::Music() : data(std::make_unique<Data>()) {}
Music::~Music() = default;
Music::Music(Music&& other) noexcept = default;
Music& Music::operator=(Music&& other) noexcept = default;
bool Music::openFromFile(const std::string& path)
{
    if(data && data->initialized) ma_sound_uninit(&data->sound);
    data = std::make_unique<Data>();
    if(ma_sound_init_from_file(&audioEngine(), path.c_str(), MA_SOUND_FLAG_STREAM,
                               nullptr, nullptr, &data->sound) != MA_SUCCESS)
        return false;
    data->initialized = true;
    ma_sound_set_volume(&data->sound, data->volume / 100.0f);
    ma_sound_set_looping(&data->sound, data->looping ? MA_TRUE : MA_FALSE);
    return true;
}
void Music::play()
{
    if(data && data->initialized && ma_sound_start(&data->sound) != MA_SUCCESS)
        throw std::runtime_error("miniaudio failed to start music playback");
}
void Music::pause()
{
    if(data && data->initialized) ma_sound_stop(&data->sound);
}
void Music::stop() { pause(); }
void Music::setVolume(float volume)
{
    if(!data) return;
    data->volume = volume;
    if(data->initialized) ma_sound_set_volume(&data->sound, volume / 100.0f);
}
void Music::setLooping(bool looping)
{
    if(!data) return;
    data->looping = looping;
    if(data->initialized) ma_sound_set_looping(&data->sound, looping ? MA_TRUE : MA_FALSE);
}
SoundSource::Status Music::getStatus() const
{
    return data ? soundStatus(&data->sound, data->initialized) : SoundSource::Status::Stopped;
}

struct Sound::Data
{
    ma_sound sound{};
    bool initialized = false;
    float volume = 100.0f;
    std::string path;
    ~Data()
    {
        if(initialized) ma_sound_uninit(&sound);
    }
};

Sound::Sound(const SoundBuffer& buffer) : data(std::make_unique<Data>())
{
    data->path = buffer.getPath();
    if(data->path.empty()) throw std::runtime_error("Cannot create sound from an unloaded SoundBuffer");
    if(ma_sound_init_from_file(&audioEngine(), data->path.c_str(), 0,
                               nullptr, nullptr, &data->sound) != MA_SUCCESS)
        throw std::runtime_error("miniaudio failed to load sound: " + data->path);
    data->initialized = true;
}
Sound::~Sound() = default;
Sound::Sound(const Sound& other) : data(std::make_unique<Data>())
{
    if(!other.data) return;
    data->path = other.data->path;
    data->volume = other.data->volume;
    if(!data->path.empty())
    {
        if(ma_sound_init_from_file(&audioEngine(), data->path.c_str(), 0,
                                   nullptr, nullptr, &data->sound) != MA_SUCCESS)
            throw std::runtime_error("miniaudio failed to copy sound: " + data->path);
        data->initialized = true;
        ma_sound_set_volume(&data->sound, data->volume / 100.0f);
    }
}
Sound& Sound::operator=(const Sound& other)
{
    if(this == &other) return *this;
    Sound copy(other);
    data = std::move(copy.data);
    return *this;
}
Sound::Sound(Sound&& other) noexcept = default;
Sound& Sound::operator=(Sound&& other) noexcept = default;
void Sound::play()
{
    if(data && data->initialized && ma_sound_start(&data->sound) != MA_SUCCESS)
        throw std::runtime_error("miniaudio failed to start sound playback");
}
void Sound::stop()
{
    if(data && data->initialized) ma_sound_stop(&data->sound);
}
void Sound::setVolume(float volume)
{
    if(!data) return;
    data->volume = volume;
    if(data->initialized) ma_sound_set_volume(&data->sound, volume / 100.0f);
}
SoundSource::Status Sound::getStatus() const
{
    return data ? soundStatus(&data->sound, data->initialized) : SoundSource::Status::Stopped;
}

}
