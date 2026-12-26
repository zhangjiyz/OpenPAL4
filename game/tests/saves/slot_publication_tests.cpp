#include "core/saves/slot_publication.h"
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

namespace fs=std::filesystem;
using pal4::portable::SlotPublication;
namespace {
void Check(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
struct Scratch {
    fs::path path=fs::temp_directory_path()/("pal4-slot-"+std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    Scratch(){Check(fs::create_directory(path),"scratch collision");}
    ~Scratch(){std::error_code ignored;fs::remove_all(path,ignored);}
};
std::string Read(const fs::path& path) {
    std::ifstream in(path,std::ios::binary);
    return {std::istreambuf_iterator<char>(in),{}};
}
void Write(const fs::path& path,const std::string& text) {
    std::ofstream out(path,std::ios::binary);
    out<<text;out.close();Check(bool(out),"stage write");
}
void ExpectFailure(SlotPublication& files) {
    try{files.Commit();}catch(const std::exception&){return;}
    throw std::runtime_error("unexpected successful publication");
}
}

int main() try {
    Scratch scratch;
    const auto dir=scratch.path/"save",dat=dir/"1.dat",png=dir/"1.png";
    auto publish=[&](const std::string& text){
        SlotPublication files(dir,1);
        Check(files.Archive().parent_path()==dir && files.Preview().parent_path()==dir,
              "cross-directory rename would trigger EXDEV on emulated storage");
        Write(files.Archive(),text);Write(files.Preview(),"png"+text);
        files.Commit();
        Check(Read(dat)==text && Read(png)=="png"+text,"slot replacement");
    };
    publish("old");
    Write(dir/"0.dat","other");
    {
        SlotPublication files(dir,1);
        Write(files.Archive(),"unverified");Write(files.Preview(),"partial");
        // Validation rejected the candidate before Commit.
    }
    Check(Read(dat)=="old" && Read(png)=="pngold","preflight changed originals");
    {
        SlotPublication files(dir,1);
        Write(files.Preview(),"pngnew");
        // Missing staged archive forces the last rename to fail after PNG publication.
        ExpectFailure(files);
    }
    Check(Read(dat)=="old" && Read(png)=="pngold","failed DAT replacement did not restore pair");
    {
        SlotPublication files(dir,1);
        Write(files.Archive(),"new");
        ExpectFailure(files);
    }
    Check(Read(dat)=="old" && Read(png)=="pngold","failed PNG replacement did not restore pair");
    publish("new");
    fs::remove(png);
    {
        SlotPublication files(dir,1);
        Write(files.Preview(),"orphan");
        ExpectFailure(files);
    }
    Check(Read(dat)=="new" && !fs::exists(png),"orphan thumbnail");
    fs::create_directory(png);
    {
        SlotPublication files(dir,1);
        Write(files.Preview(),"new");Write(files.Archive(),"bad");
        ExpectFailure(files);
    }
    Check(Read(dat)=="new" && fs::is_directory(png),"non-file preview not protected");
    fs::remove(png);
    publish("retry");
    Check(Read(dir/"0.dat")=="other","other slot overwritten");
    Check(std::distance(fs::directory_iterator(dir),fs::directory_iterator{})==3,"stale staging files");
    std::cout<<"slot publication: same directory, overwrite, rollback and retry passed\n";
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
