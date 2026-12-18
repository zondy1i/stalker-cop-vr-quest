#pragma once
#include <utility>
#include <initializer_list>
#include <string_view>

namespace copvr::batch {
enum class Mode { none, probe, pair, discard };
struct Options {
    Mode mode{};
    bool ab{};
    explicit Options(std::string_view args) {
        const bool conflict=argsConflict(args);
        unsigned count=0;
        while(!args.empty()){
            const auto delim=args.find_first_of(" \t\r\n");
            const auto key=args.substr(0,delim);
            if(key=="-copvr_batch_probe"){mode=Mode::probe;++count;}
            for(const auto& item:{std::pair{"-copvr_batch_pair",Mode::pair},std::pair{"-copvr_batch_discard",Mode::discard}}){
                const std::string_view flag=item.first;
                if(key==flag||(key.size()==flag.size()+3 && key.substr(0,flag.size())==flag && key.substr(flag.size())=="_ab")){
                    mode=item.second;ab=key!=flag;++count;
                }
            }
            if(delim==args.npos)break;
            args.remove_prefix(delim+1);
        }
        if(count!=1||conflict)mode=Mode::none;
    }
private:
    static bool argsConflict(std::string_view line){
        return line.find("-copvr_thread_submit_ab")!=line.npos || line.find("-copvr_compact_stream")!=line.npos;
    }
};
inline bool canDefer(bool wanted,bool producer,bool foreign,bool layered,unsigned layer,unsigned storage){
    return wanted&&producer&&!foreign&&layered&&layer==0&&storage!=0;
}
inline bool validAttachments(int count,const void* list){return list && count>0 && count<=16;}
}
