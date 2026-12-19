#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace copvr::npc_audio {
// The native sound player tests .ogg and then every decimal suffix 0..N-1.
// Lua prefers .ogg, otherwise 1,2,... up to the first gap. Keep both rules.
// Data is local to one lookup. No stale filesystem or sound ownership state.
struct SoundSeries
{
    static constexpr unsigned limit=128;
    std::uint64_t numbered[2]{};
    bool plain{};

    bool has(unsigned index) const
    {
        return index<limit && (numbered[index>>6] & (std::uint64_t{1}<<(index&63)))!=0;
    }

    // The VFS catalogue uses strcmp ordering. Start at lower_bound(stem).
    // Only publish complete results. A very broad stem uses stock lookups.
    template<class Iterator,class Name>
    bool collect(const char* stem,Iterator it,Iterator end,Name name)
    {
        const auto size=std::strlen(stem);
        SoundSeries found;
        unsigned count=0;
        for (;it!=end;++it)
        {
            const char* file=name(*it);
            if (std::strncmp(file,stem,size)!=0) break;
            const char* suffix=file+size;
            if (static_cast<unsigned char>(*suffix)>'9') break;
            if (++count>256) return false;
            if (*suffix=='.')
            {
                if (std::strcmp(suffix,".ogg")==0) found.plain=true;
                continue;
            }
            if (*suffix<'0' || (*suffix=='0' && suffix[1]!='.')) continue;

            unsigned n=0;
            do
            {
                n=n*10+unsigned(*suffix-'0');
                ++suffix;
            }
            while (n<limit && *suffix>='0' && *suffix<='9');
            if (n<limit && std::strcmp(suffix,".ogg")==0)
                found.numbered[n>>6]|=std::uint64_t{1}<<(n&63);
        }
        *this=found;
        return true;
    }
};
}
