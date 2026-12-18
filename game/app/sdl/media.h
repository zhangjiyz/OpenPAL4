#pragma once
#include "core/session/game_session.h"
#include "media/video/movie_events.h"
#include <memory>
#include <list>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <functional>
#include <span>
#include <utility>

namespace pal4::sdl_game {
class Audio;
class MoviePlayer;
class Media {
public:
    explicit Media(portable::ChapterHost&,std::string audio_backend={});
    ~Media();
    void Poll();
    // Opens the actual shared SDL mixer on demand. Spatial loopback borrowers
    // must retire before this Media owner or a subsequent movie handoff.
    void EnsureAudioOutput();
    bool PlayingMovie() const;
#if defined(__ANDROID__) || defined(__APPLE__)
    std::uint64_t MoviePlaybackId() const noexcept {return movie_ ? movie_playback_id_ : 0;}
#endif
    bool MovieLoaded() const noexcept;
    std::uint64_t MovieFrames() const noexcept;
    std::string_view TitleMovieMember() const noexcept {return title_movie_member_;}
    // Title preview has no script wait; it shares the archive and decoder.
    void PlayTitleMovie(std::string_view name);
    bool SkipMovie(std::string_view source);
    // Events belong to this Media lifetime. Generation and operation identify
    // the actual MediaServices command; sequence orders all observed events.
    const std::vector<MovieEvent>& MovieEvents() const noexcept {return movie_events_;}
    void DrawMovie(int width,int height);
    using MovieFrameSink=std::function<void(std::span<const std::uint8_t>,int,int)>;
    void SetMovieFrameSink(MovieFrameSink sink) {movieFrameSink_=std::move(sink);}
    void Pause(bool);
    void SetMovieSpeed(double speed);
private:
    portable::ChapterHost& host_;
    portable::MediaServices* bound_media_services_{};
    std::uint64_t bound_media_generation_{};
    std::unique_ptr<MoviePlayer> movie_;
    std::unique_ptr<Audio> audio_;
    // Only extracted compressed audio, never live mixer or script state.
    struct Track {
        std::filesystem::path archive;
        std::filesystem::file_time_type modified;
        std::uintmax_t file_size;
        std::string member;
        std::vector<std::uint8_t> bytes;
    };
    std::list<Track> tracks_;
    std::vector<std::uint8_t> ReadMusic(const std::string& member);
    void StartMusic(const portable::MediaCommand&);
    std::optional<portable::MediaCommand> pending_;
    bool paused_{};
    double movie_speed_{1.0};
    std::string audio_backend_;
    std::vector<MovieEvent> movie_events_;
    bool movie_started_{};
#if defined(__ANDROID__) || defined(__APPLE__)
    std::uint64_t movie_playback_id_{};
#endif
    bool title_movie_{};
    std::string title_movie_member_;
    MovieFrameSink movieFrameSink_;
    void RecordMovieEvent(MovieEventKind,std::string detail={});
    void FinishMedia(bool success,std::string error={});
    void StartMovie(std::string_view name);
    void RestoreGraphics();
    void ResetMovie();
};
}
