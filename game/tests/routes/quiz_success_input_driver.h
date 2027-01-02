#pragma once
#include "core/resources/original_database.h"
#include "core/saves/settings.h"
#include <SDL.h>
#include <algorithm>
#include <array>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
#include <utility>

// Read-only observations from the live title/quiz/modal owners. SDL key events
// returned by Step must be queued by the host and processed on a later frame.
struct QuizInputObservation {
    bool title_visible{}, quiz_visible{}, tutorial_visible{}, result_visible{}, panel_visible{};
    bool result_ok_only{};
    unsigned category{}, question_index{}, question_count{};
    int selected_answer{-1}; // zero-based; -1 when no answer is selected
    std::string result_text;
    pal4::portable::Settings settings;
};

class QuizSuccessInputDriver final {
    enum class Phase { title, open, tutorial, question, advance, result, close_result, next_category, close_quiz, title_restored, done };
    Phase phase_{Phase::title};
    std::array<std::vector<pal4::portable::OriginalQuizQuestion>,3> questions_;
    std::string success_text_;
    std::filesystem::path settings_path_;
    unsigned title_moves_{},category_{},index_{},answered_{};
    bool require_tutorial_{}, saw_tutorial_{};
    static void Check(bool condition,const char* message){if(!condition)throw std::runtime_error(message);}
public:
    QuizSuccessInputDriver(std::span<const pal4::portable::OriginalQuizQuestion> source,
                           const pal4::portable::TextCatalog& strings,
                           std::filesystem::path settings_path,bool require_tutorial)
        :settings_path_(std::move(settings_path)),require_tutorial_(require_tutorial){
        for(const auto& question:source){
            Check(question.right_answer>=1 && question.right_answer<=3,"quiz test source answer outside 1..3");
            Check(question.category>=1 && question.category<=3,"quiz test source category outside 1..3");
            questions_[question.category-1].push_back(question);
        }
        Check(std::all_of(questions_.begin(),questions_.end(),[](const auto& entries){return !entries.empty();}),
              "quiz test has an empty category");
        const auto success=strings.find(215);
        Check(success!=strings.end(),"quiz test success text missing");success_text_=success->second;
    }
    bool Complete()const noexcept{return phase_==Phase::done;}
    unsigned Answered()const noexcept{return answered_;}
    std::optional<SDL_Keycode> Step(const QuizInputObservation& live){
        switch(phase_){
        case Phase::title:
            Check(live.title_visible && !live.quiz_visible,"quiz test expected title");
            Check(std::all_of(live.settings.pal_test_results.begin(),live.settings.pal_test_results.end(),
                [](auto result){return result==0;}),"quiz test requires initially unfinished categories");
            if(title_moves_++<6)return SDLK_DOWN;
            phase_=Phase::open;return SDLK_RETURN;
        case Phase::open:
            Check(live.quiz_visible && !live.title_visible,"quiz test failed to open from title");
            if(live.tutorial_visible){saw_tutorial_=true;phase_=Phase::tutorial;return SDLK_RETURN;}
            Check(!require_tutorial_,"quiz test expected source tutorial 11");phase_=Phase::question;
            [[fallthrough]];
        case Phase::question: {
            Check(live.quiz_visible && !live.tutorial_visible && !live.result_visible && live.panel_visible,
                  "quiz test expected active question panel");
            const auto& questions=questions_[category_];
            Check(live.category==category_ && live.question_count==questions.size() && live.question_index==index_,
                  "quiz test question collection or index mismatch");
            Check(live.selected_answer>=0 && live.selected_answer<=2,"quiz test invalid live answer selection");
            const int target=int(questions.at(index_).right_answer)-1;
            if(live.selected_answer<target)return SDLK_DOWN;
            if(live.selected_answer>target)return SDLK_UP;
            phase_=Phase::advance;return SDLK_RETURN;
        }
        case Phase::tutorial:
            Check(live.quiz_visible && !live.tutorial_visible,"quiz tutorial did not close");
            phase_=Phase::question;return Step(live);
        case Phase::advance:
            ++index_;++answered_;
            if(index_==questions_[category_].size()){phase_=Phase::result;return Step(live);}
            Check(live.question_index==index_,"quiz did not advance after confirmation");
            phase_=Phase::question;return Step(live);
        case Phase::result: {
            Check(live.quiz_visible && live.result_visible && !live.panel_visible,"quiz success result missing");
            Check(live.result_ok_only,"quiz result must show only the OK button");
            Check(live.result_text==success_text_,"quiz success result text mismatch");
            Check(live.settings.pal_test_results[category_]==1,"quiz live completion flag missing");
            Check(std::filesystem::exists(settings_path_),"quiz settings file missing");
            const auto persisted=pal4::portable::FileSettingsStore(settings_path_).Load();
            Check(persisted.pal_test_results[category_]==1,"quiz completion not persisted");
            Check(!require_tutorial_ || saw_tutorial_,"quiz tutorial was not observed");
            phase_=Phase::close_result;return SDLK_RETURN;
        }
        case Phase::close_result:
            Check(live.quiz_visible && !live.result_visible && !live.panel_visible,"quiz result did not dismiss");
            if(category_+1<questions_.size()){
                ++category_;index_=0;phase_=Phase::next_category;return SDLK_RIGHT;
            }
            phase_=Phase::close_quiz;return SDLK_ESCAPE;
        case Phase::next_category:
            Check(live.quiz_visible && !live.result_visible && !live.panel_visible,"quiz category menu missing");
            phase_=Phase::question;return SDLK_RETURN;
        case Phase::close_quiz:
            Check(!live.quiz_visible && live.title_visible,"quiz did not restore title");
            phase_=Phase::title_restored;
            [[fallthrough]];
        case Phase::title_restored:
            Check(std::all_of(live.settings.pal_test_results.begin(),live.settings.pal_test_results.end(),
                [](auto result){return result==1;}),"quiz flag lost on return to title");
            phase_=Phase::done;return {};
        case Phase::done:return {};
        }
        throw std::logic_error("invalid quiz test phase");
    }
};
