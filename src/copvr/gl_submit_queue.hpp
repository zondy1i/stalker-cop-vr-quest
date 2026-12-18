#pragma once
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <type_traits>
#include <vector>

namespace copvr::glsubmit {
// Bounded command storage. A block has a single owner: producer, ready queue,
// consumer, or free pool. No pointer into a producer's temporary data escapes.
class Queue {
    static constexpr size_t blockBytes=64*1024, blockCount=16, alignment=16;
    static constexpr size_t frameBlocks=96, frameCommands=512;
    static constexpr size_t largeLimit=16*1024*1024, largeCapacity=2*largeLimit+2*blockBytes;
    struct Completion { bool done{}; };
    struct Header { void (*execute)(const void*); size_t bytes; Completion* completion; };
    struct Entry { void (*execute)(const void*); size_t bytes; };
    static_assert(sizeof(Entry)==alignment);
    struct Block { bool compact{}; Completion* end{}; alignas(16) std::array<std::byte,blockBytes> data; size_t used{},count{},skip{}; };
    std::array<Block,blockCount> blocks_;
    std::unique_ptr<Block[]> extra_;
    bool frameMode_{};
    size_t commandsPerBlock_{64};
    size_t largeInFlight_{};
    std::vector<Block*> free_,ready_;
    Block* writing_{};
    // The consumer never touches this lock/cache line. Recording a command
    // must not contend with the driver's simultaneous execution of a block.
    std::mutex producerMutex_;
    // Commands from the engine are single-producer. Unexpected synchronous
    // callers must still serialize with them, including inside a partial block.
    struct WriterGate {
        std::atomic_flag busy=ATOMIC_FLAG_INIT;
        void lock(){while(busy.test_and_set(std::memory_order_acquire))std::this_thread::yield();}
        void unlock(){busy.clear(std::memory_order_release);}
    };
    alignas(64) WriterGate gate_;
    bool compact_{};
    alignas(64) char isolate_{};
    std::mutex mutex_;
    std::condition_variable changed_;
    std::thread worker_;
    bool quitting_{};
    static size_t aligned(size_t n){return (n+alignment-1)&~(alignment-1);}
    void publish(){if(writing_&&writing_->used){std::lock_guard lock(mutex_);ready_.push_back(writing_);writing_=nullptr;changed_.notify_all();}}
    Block* acquireBlock(bool compact){
        std::unique_lock lock(mutex_);
        changed_.wait(lock,[&]{return !free_.empty();});
        Block* b=free_.back();free_.pop_back();
        b->used=b->count=b->skip=0;b->compact=compact;b->end=nullptr;
        return b;
    }
    // Only the engine owner appends data. A release store commits a complete
    // immutable prefix. The gate protects page changes, not individual draws.
    bool streaming_{};
    std::thread::id owner_;
    alignas(64) std::atomic<size_t> committed_{};
    void rotate(){
        if(!writing_)return;
        committed_.store(0,std::memory_order_relaxed);
        publish();
    }
    template<class P> void stream(const P& args,void(*fn)(const void*),const void* data,size_t bytes){
        constexpr size_t prefix=sizeof(Entry)+((sizeof(P)+alignment-1)&~(alignment-1));
        const size_t total=prefix+aligned(bytes);
        if(total>blockBytes)std::terminate();
        if(!writing_||writing_->used+total>blockBytes){
            std::lock_guard lock(producerMutex_);
            rotate();
            writing_=acquireBlock(true);
        }
        auto& b=*writing_;
        auto* dst=b.data.data()+b.used;
        Entry h{fn,total};
        std::memcpy(dst,&h,sizeof h);
        std::memcpy(dst+sizeof h,&args,sizeof args);
        if(bytes)std::memcpy(dst+prefix,data,bytes);
        b.used+=total;
        committed_.store(b.used,std::memory_order_release);
        if(++b.count>=192){std::lock_guard lock(producerMutex_);rotate();}
    }
    // A foreign synchronous caller must see all commands already committed.
    // Copy only that prefix, never touch the writer's mutable cursor or suffix.
    // skip is read only after the gate hands the page to the consumer.
    void prefixLocked(){
        if(std::this_thread::get_id()==owner_){rotate();return;}
        const size_t limit=committed_.load(std::memory_order_acquire);
        if(!writing_||limit<=writing_->skip)return;
        auto* b=acquireBlock(true);
        b->used=limit-writing_->skip;
        std::memcpy(b->data.data(),writing_->data.data()+writing_->skip,b->used);
        writing_->skip=limit;
        std::lock_guard lock(mutex_);
        ready_.push_back(b);changed_.notify_all();
    }
    template<class P> void streamSync(const P& args,void(*fn)(const void*),Completion* done){
        std::lock_guard gate(producerMutex_);
        prefixLocked();
        auto* b=acquireBlock(true);
        b->used=sizeof(Entry)+aligned(sizeof(P));b->end=done;
        Entry h{fn,b->used};
        std::memcpy(b->data.data(),&h,sizeof h);
        std::memcpy(b->data.data()+sizeof h,&args,sizeof args);
        std::lock_guard lock(mutex_);
        ready_.push_back(b);changed_.notify_all();
    }
    template<class P> void record(const P& args,void(*fn)(const void*),const void* data,size_t bytes,Completion* end){
        constexpr size_t prefix=sizeof(Entry)+((sizeof(P)+alignment-1)&~(alignment-1));
        if(bytes>maxPayload||prefix+aligned(bytes)>blockBytes)std::terminate();
        const size_t total=prefix+aligned(bytes);
        std::lock_guard lock(gate_);
        if(writing_&&writing_->used+total>blockBytes)publish();
        if(!writing_)writing_=acquireBlock(true);
        auto& b=*writing_;
        auto* dst=b.data.data()+b.used;
        Entry h{fn,total};
        std::memcpy(dst,&h,sizeof h);
        std::memcpy(dst+sizeof h,&args,sizeof args);
        if(bytes)std::memcpy(dst+prefix,data,bytes);
        b.used+=total;b.end=end;
        // A synchronous record is always the last entry. One completion
        // belongs to the whole block, never to an individual async entry.
        if(++b.count>=commandsPerBlock_||end)publish();
    }
    void append(void(*fn)(const void*),const void* args,size_t bytes,const void* extra,size_t extraBytes,Completion* completion){
        const size_t total=aligned(sizeof(Header))+aligned(bytes)+aligned(extraBytes);
        // Oversized payloads must use synchronous caller-owned storage.
        if(total>blockBytes) std::terminate();
        std::lock_guard producerLock(producerMutex_);
        if(writing_&&writing_->used+total>blockBytes)publish();
        if(!writing_)writing_=acquireBlock(false);
        auto* p=writing_->data.data()+writing_->used;
        Header h{fn,total,completion};std::memcpy(p,&h,sizeof(h));
        std::memcpy(p+aligned(sizeof(Header)),args,bytes);
        if(extraBytes)std::memcpy(p+aligned(sizeof(Header))+aligned(bytes),extra,extraBytes);
        writing_->used+=total;++writing_->count;
        if(completion||writing_->count>=commandsPerBlock_)publish();
    }
    // Keep an oversized upload in one native GL call. Its POD descriptor
    // travels in the same FIFO as every other entry; the consumer releases
    // the private aligned copy only after native GL has consumed its bytes.
    struct alignas(alignment) Chunk { std::byte bytes[alignment]; };
    struct Large {
        Queue* owner;
        Chunk* storage;
        size_t bytes;
        void (*execute)(const void*);
    };
    static void executeLarge(const void* ptr){
        Large cmd;
        std::memcpy(&cmd,ptr,sizeof cmd);
        cmd.execute(cmd.storage);
        delete[] cmd.storage;
        std::lock_guard lock(cmd.owner->mutex_);
        cmd.owner->largeInFlight_-=cmd.bytes;
        cmd.owner->changed_.notify_all();
    }
    template<class P> void upload(const P& args,void(*fn)(const void*),const void* data,size_t bytes){
        if(!frameMode_||!data||bytes>largeLimit||sizeof(P)>blockBytes)std::terminate();
        const size_t total=aligned(sizeof(P))+aligned(bytes);
        {
            std::unique_lock lock(mutex_);
            if(largeInFlight_+total>largeCapacity){
                // A partially recorded block can own earlier allocations.
                // Publish it without holding the consumer's mutex before waiting.
                lock.unlock();
                flush();
                lock.lock();
                changed_.wait(lock,[&]{return largeInFlight_+total<=largeCapacity;});
            }
            largeInFlight_+=total;
        }
        auto* storage=new Chunk[total/alignment];
        std::memcpy(storage,&args,sizeof args);
        std::memcpy(storage+aligned(sizeof(P))/alignment,data,bytes);
        const Large cmd{this,storage,total,fn};
        if(streaming_)stream(cmd,executeLarge,nullptr,0);
        else if(compact_)record(cmd,executeLarge,nullptr,0,nullptr);
        else append(executeLarge,&cmd,sizeof cmd,nullptr,0,nullptr);
    }
    void consume(){
        for(;;){
            Block* b{};
            {std::unique_lock lock(mutex_);changed_.wait(lock,[&]{return quitting_||!ready_.empty();});
             if(ready_.empty()&&quitting_)return;b=ready_.front();ready_.erase(ready_.begin());}
            if(b->compact){
                for(size_t offset=b->skip;offset<b->used;){
                    Entry h;std::memcpy(&h,b->data.data()+offset,sizeof h);
                    h.execute(b->data.data()+offset+sizeof h);
                    offset+=h.bytes;
                }
            }else for(size_t offset=0;offset<b->used;){
                Header h{};std::memcpy(&h,b->data.data()+offset,sizeof(h));
                h.execute(b->data.data()+offset+aligned(sizeof(Header)));
                if(h.completion){std::lock_guard lock(mutex_);h.completion->done=true;changed_.notify_all();}
                offset+=h.bytes;
            }
            {std::lock_guard lock(mutex_);if(b->end)b->end->done=true;free_.push_back(b);changed_.notify_all();}
        }
    }
public:
    // Called only by the owner while the previous eye is fully drained,
    // before releasing active=true to other threads.
    void setCompact(bool value){if(writing_)std::terminate();compact_=value;}
    void setStreaming(bool on){
        if(writing_||committed_.load()||(on&&(!frameMode_||compact_)))std::terminate();
        streaming_=on;owner_=std::this_thread::get_id();
    }
    bool frameMode() const {return frameMode_;}
    void setFrameMode(bool enabled){
        if(frameMode_==enabled)return;
        if(writing_)std::terminate();
        std::unique_lock lock(mutex_);
        // A non-compact sync wakes the caller immediately before the final
        // block is returned. Wait for that block before rebuilding the pool.
        changed_.wait(lock,[&]{return free_.size()==(frameMode_?frameBlocks:blockCount);});
        if(enabled&&!extra_)extra_.reset(new Block[frameBlocks-blockCount]);
        if(enabled){free_.reserve(frameBlocks);ready_.reserve(frameBlocks);}
        free_.clear();
        for(auto& b:blocks_)free_.push_back(&b);
        if(enabled)for(size_t i=0;i<frameBlocks-blockCount;++i)free_.push_back(extra_.get()+i);
        commandsPerBlock_=enabled?frameCommands:64;
        frameMode_=enabled;
    }
    Queue(){free_.reserve(blockCount);ready_.reserve(blockCount);for(auto& b:blocks_)free_.push_back(&b);worker_=std::thread([this]{consume();});}
    Queue(const Queue&)=delete;
    ~Queue(){sync([]{});{std::lock_guard lock(mutex_);quitting_=true;changed_.notify_all();}worker_.join();}
    template<class P> void command(const P& p,void(*fn)(const void*),const void* data=nullptr,size_t bytes=0){
        static_assert(std::is_trivially_copyable_v<P>);
        if(bytes>maxPayload)return upload(p,fn,data,bytes);
        if(streaming_)return stream(p,fn,data,bytes);
        if(compact_)return record(p,fn,data,bytes,nullptr);
        append(fn,&p,sizeof(P),data,bytes,nullptr);
    }
    template<class P> static const void* payload(const void* p){return static_cast<const std::byte*>(p)+aligned(sizeof(P));}
    template<class F> void sync(F&& fn){
        using T=std::remove_reference_t<F>;
        struct Call {T* fn;};Call call{&fn};Completion done;
        auto invoke=+[](const void* p){(*static_cast<const Call*>(p)->fn)();};
        if(streaming_)streamSync(call,invoke,&done);
        else if(compact_)record(call,invoke,nullptr,0,&done);
        else append(invoke,&call,sizeof(call),nullptr,0,&done);
        std::unique_lock lock(mutex_);changed_.wait(lock,[&]{return done.done;});
    }
    static constexpr size_t maxPayload=blockBytes-1024;
    bool acceptsUpload(size_t bytes,const void* source) const {
        return bytes<=maxPayload||(frameMode_&&(!source||bytes<=largeLimit));
    }
    // Coarse renderer commands can replace hundreds of scalar wrappers. Start
    // their work immediately instead of waiting for the old 64-command cutoff.
    void flush(){if(streaming_){std::lock_guard lock(producerMutex_);prefixLocked();return;}if(compact_){std::lock_guard lock(gate_);publish();return;}std::lock_guard producerLock(producerMutex_);publish();}
};
}
