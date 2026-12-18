#pragma once
#include "arch_worker.hpp"
#include "vr_profile.hpp"

struct lua_State;
#if defined(__ANDROID__)
extern "C" int copvr_gc_prework(lua_State*, int);
extern "C" lua_State* copvr_pipeline_current_vm();
#endif

namespace copvr::pipeline {
// script_gc completes before DoRender. The render producer always joins
// before leaving the static queue, well before next frame's script_gc.
struct Ticket {
    lua_State* vm{};
    unsigned frame{};
    int us{};
};
struct Session {
    Ticket offer{}, paid{};
    bool credited{};
    bool publish(lua_State* vm, unsigned frame, int us) {
        credited = paid.vm && paid.vm == vm && paid.frame + 1u == frame && paid.us == us;
        paid = {};
        offer = {vm,frame,us};
        return credited;
    }
};
inline Session session;

class Lease {
    arch::Worker* thread{};
    Ticket ticket{};
    static void run(void* ctx) {
        auto& self = *static_cast<Lease*>(ctx);
        const double start = profileClockMs();
#if defined(__ANDROID__)
        self.result = copvr_gc_prework(self.ticket.vm,self.ticket.us);
#endif
        self.workMs = profileClockMs() - start;
    }
public:
    double workMs{}, waitMs{};
    int result{-2}, budget{};
    bool credit{};
    Lease() = default;
    Lease(const Lease&) = delete;
    Lease& operator=(const Lease&) = delete;
    void start(unsigned frame) {
#if defined(__ANDROID__)
        ticket = session.offer;
        session.offer = {};
        if (!ticket.vm || ticket.frame != frame || ticket.us <= 0 ||
            ticket.us > 10000 || ticket.vm != copvr_pipeline_current_vm()) return;
        credit = session.credited;
        budget = ticket.us;
        static arch::Worker worker;
        thread = &worker;
        thread->start(run,this);
#endif
    }
    void join() {
        if (!thread) return;
        const double start = profileClockMs();
        thread->finish();
        waitMs = profileClockMs()-start;
        thread = nullptr;
        // A phase boundary without a full quantum leaves the next GC
        // appointment in place, including the normal atomic/finalizer steps.
        if (result == 1) session.paid = ticket;
    }
    ~Lease(){join();}
};
}
