#include "media/video/movie_player.h"
#include "movie_player.h"
#include <stdexcept>
namespace pal4::sdl_game {
namespace {
class FfmpegMoviePlayer final : public MoviePlayer {
public:
    FfmpegMoviePlayer(const std::string& package,const std::string& member,bool audio)
        : player_(package,member,audio) {}
    void Poll(std::ostream& trace) override {
        player_.Poll(trace); loaded=player_.loaded; ended=player_.ended;
        frames=player_.frames; position=player_.position;
    }
    void Pause(bool value) override { player_.Pause(value); }
    void SetSpeed(double value) override { player_.SetSpeed(value); }
    void Draw(int width,int height,const MovieFrameSink& sink) override {
        if(!sink || width<=0 || height<=0)throw std::logic_error("Vulkan movie frame sink is unavailable");
        player_.Draw(sink); frames=player_.frames;
    }
    std::string Error() const override { return player_.error; }
private:
    pal4::ffmpeg::MoviePlayer player_;
};
}
std::unique_ptr<MoviePlayer> OpenMoviePlayer(const std::string& package,const std::string& member,
                                              bool,std::vector<std::uint8_t>,std::string_view backend) {
    return std::make_unique<FfmpegMoviePlayer>(package,member,backend!="null");
}
}
