#pragma once
#include <condition_variable>
#include <cstdlib>
#include <exception>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#if defined(__ANDROID__) || defined(__linux__) || defined(__APPLE__)
#include <pthread.h>
#endif

namespace pal4::portable {
// One producer, one persistent worker, at most one outstanding batch. The
// producer owns all frame data and must Wait before reusing or releasing it.
// No work stealing: a graphics command buffer always has one exclusive writer.
class FrameWorker final {
    const char* name_;
    std::mutex mutex_;
    std::condition_variable changed_;
    std::thread thread_;
    std::function<void()> task_;
    std::exception_ptr error_;
    enum class State { idle, pending, done, stop };
    State state_=State::idle;
    bool disabled_=false;

    void Run() {
#if defined(__ANDROID__) || defined(__linux__)
        pthread_setname_np(pthread_self(),name_);
#elif defined(__APPLE__)
        pthread_setname_np(name_);
#endif
        std::unique_lock lock(mutex_);
        for(;;){
            changed_.wait(lock,[&]{return state_==State::pending || state_==State::stop;});
            if(state_==State::stop)return;
            auto task=std::move(task_);
            lock.unlock();
            std::exception_ptr failure;
            try{task();}catch(...){failure=std::current_exception();}
            task=nullptr;
            lock.lock();
            error_=std::move(failure);
            state_=State::done;
            changed_.notify_one();
        }
    }
public:
    // Use a string literal so the name also survives lazy startup.
    explicit FrameWorker(const char* name="PAL4-Frame") noexcept:name_(name){}
    FrameWorker(const FrameWorker&)=delete;
    FrameWorker& operator=(const FrameWorker&)=delete;
    ~FrameWorker(){
        if(!thread_.joinable())return;
        try{Wait();}catch(...){}
        {
            std::lock_guard lock(mutex_);
            state_=State::stop;
            changed_.notify_one();
        }
        thread_.join();
    }
    static bool Enabled() noexcept {
        static const bool enabled=[]{
            const auto* value=std::getenv("PAL4_FRAME_WORKERS");
            if(value)return value[0]!='0';
            return std::thread::hardware_concurrency()!=1;
        }();
        return enabled;
    }
    // A false result leaves the caller responsible for executing the batch.
    bool Submit(std::function<void()> task){
        if(!task || disabled_ || !Enabled())return false;
        std::lock_guard lock(mutex_);
        if(state_!=State::idle)return false;
        if(!thread_.joinable()){
            try{thread_=std::thread([this]{Run();});}
            catch(...){disabled_=true;return false;}
        }
        task_=std::move(task);
        state_=State::pending;
        changed_.notify_one();
        return true;
    }
    void Wait(){
        std::unique_lock lock(mutex_);
        changed_.wait(lock,[&]{return state_!=State::pending;});
        auto failure=std::exchange(error_,{});
        state_=State::idle;
        lock.unlock();
        if(failure)std::rethrow_exception(failure);
    }
};
}
