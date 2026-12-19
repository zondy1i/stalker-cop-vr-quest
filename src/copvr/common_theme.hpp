#pragma once
namespace copvr::npc_audio {
// The stock npc_sound script temporarily uses the common voice bank for
// prefix=false. Keep both game callbacks and restore the old voice even if
// construction throws. Registration still goes through the original NPC.
template<class Prefix,class Object,class SoundType>
unsigned addCommon(Object* npc,const char* path,unsigned count,SoundType type,unsigned id,bool combat)
{
    if (!npc || !path) return 0;
    const auto* voice=npc->sound_prefix();
    if (!voice) return 0;
    struct Restore
    {
        Object* npc;
        Prefix old;
        ~Restore(){npc->sound_prefix(old.c_str());}
    } restore{npc,Prefix(voice)};
    npc->sound_prefix("characters_voice\\");
    return combat ? npc->add_combat_sound(path,count,type,2,1,id,"bip01_head")
                  : npc->add_sound(path,count,type,2,1,id);
}
}
