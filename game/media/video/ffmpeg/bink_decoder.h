#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace pal4::ffmpeg {
struct MovieFrame {
    enum class Kind { video, audio } kind;
    double time{};
    int width{},height{},sample_rate{};
    std::vector<std::uint8_t> bytes;
};
class BinkDecoder {
public:
    BinkDecoder(const std::string& package,const std::string& member);
    ~BinkDecoder();
    BinkDecoder(const BinkDecoder&)=delete;
    BinkDecoder& operator=(const BinkDecoder&)=delete;
    bool Next(MovieFrame& frame);
private:
    struct Impl;std::unique_ptr<Impl> impl_;
};
}
