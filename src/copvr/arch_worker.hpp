#pragma once
#include <condition_variable>
#include <mutex>
#include <thread>
namespace copvr::arch {
// Single producer, single job in flight, no frame buffering. Mutex release
// publishes both the sealed input and the finished output on weakly ordered CPUs.
class Worker {
    using Work=void(*)(void*);
    std::mutex lock;
    std::condition_variable changed;
    Work job{};
    void* arg{};
    bool stop{};
    std::thread thread;
    void loop(){
        std::unique_lock<std::mutex> l(lock);
        for(;;){
            changed.wait(l,[this]{return job||stop;});
            if(stop)return;
            auto fn=job;
            auto data=arg;
            l.unlock();
            fn(data);
            l.lock();
            arg=nullptr;job=nullptr;
            changed.notify_one();
        }
    }
public:
    Worker():thread([this]{loop();}){}
    Worker(const Worker&)=delete;
    Worker& operator=(const Worker&)=delete;
    void start(Work fn,void* context=nullptr){
        std::unique_lock<std::mutex> l(lock);
        changed.wait(l,[this]{return !job;});
        arg=context;job=fn;
        changed.notify_one();
    }
    void finish(){
        std::unique_lock<std::mutex> l(lock);
        changed.wait(l,[this]{return !job;});
    }
    ~Worker(){
        finish();
        {std::lock_guard<std::mutex> l(lock);stop=true;}
        changed.notify_one();
        thread.join();
    }
};
}
