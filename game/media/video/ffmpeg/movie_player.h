#pragma once

#include "bink_decoder.h"

#include <SDL.h>
#include <functional>
#include <iosfwd>
#include <mutex>
#include <optional>
#include <span>

namespace pal4::ffmpeg {

class MoviePlayer {
public:
    MoviePlayer(const std::string& package, const std::string& member, bool audioEnabled);
    ~MoviePlayer();
    void Pause(bool paused);
    void SetSpeed(double speed);
    void Poll(std::ostream& trace);
    void Draw(const std::function<void(std::span<const std::uint8_t>, int, int)>& sink);

    bool loaded = false;
    bool ended = false;
    std::string error;
    unsigned frames = 0;
    double position = 0.0;

private:
    void QueueAudio(const MovieFrame& frame);
    static void SDLCALL MixMovie(int,void*,int,void*);
    bool AudioDrained();
    void AdvanceClock();
    BinkDecoder decoder_;
    std::optional<MovieFrame> next_;
    std::optional<MovieFrame> image_;
    std::mutex audioMutex_;
    SDL_AudioStream* audioStream_ = nullptr;
    int outputRate_ = 0;
    bool mixerOwned_ = false;
    bool mixerAttached_ = false;
    bool audioFlushed_ = false;
    std::uint64_t clockMs_;
    double speed_ = 1.0;
    double endTime_ = 0.0;
    double videoInterval_ = 0.0;
    bool audioEnabled_;
    bool audioInitialized_ = false;
    bool paused_ = false;
    bool eof_ = false;
};

} // namespace pal4::ffmpeg
