#pragma once
#include "xrMaterialSystem/GameMtlLib.h"

class CPhysicsShellHolder;

class CPHSoundPlayer
{
    ref_sound m_sound;
    CPhysicsShellHolder* m_object;
    u32 m_nextPlayTime = 0;
    u32 m_burstWindowStart = 0;
    u8 m_burstCount = 0;

public:
    void Play(SGameMtlPair* mtl_pair, const Fvector& pos);
    CPHSoundPlayer(CPhysicsShellHolder* m_object);
    virtual ~CPHSoundPlayer();

private:
};
