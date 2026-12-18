#include "StdAfx.h"

#include "PHSoundPlayer.h"
#include "PhysicsShellHolder.h"
CPHSoundPlayer::CPHSoundPlayer(CPhysicsShellHolder* obj) { m_object = obj; }
CPHSoundPlayer::~CPHSoundPlayer()
{
    m_sound.stop();
    m_object = NULL;
}

void CPHSoundPlayer::Play(SGameMtlPair* mtl_pair, const Fvector& pos)
{
    if (!m_object || m_sound._feedback())
        return;

    const u32 now = Device.dwTimeGlobal;
    // Per-object anti-spam: stops wedged/jittering physics objects from flooding OpenAL and silencing all game audio!
    if (now < m_nextPlayTime)
        return;

    Fvector vel;
    m_object->PHGetLinearVell(vel);
    if (vel.square_magnitude() <= 0.36f) // ignore tiny resting jitter (< 0.6 m/s)
        return;

    if (now - m_burstWindowStart > 2000)
    {
        m_burstWindowStart = now;
        m_burstCount = 0;
    }
    if (m_burstCount >= 4)
    {
        // Object is repeatedly thrashing in geometry — mute its collision sounds for 3 seconds
        m_nextPlayTime = now + 3000;
        return;
    }

    // Global physics collision sound budget: max 3 sounds per 150ms across the entire world
    static u32 s_globalWindowStart = 0;
    static u8 s_globalCount = 0;
    if (now - s_globalWindowStart > 150)
    {
        s_globalWindowStart = now;
        s_globalCount = 0;
    }
    if (s_globalCount >= 3)
        return;

    if (mtl_pair->CollideSounds.empty())
        return;

    m_burstCount++;
    m_nextPlayTime = now + 300;
    s_globalCount++;

    ref_sound& randSound = mtl_pair->CollideSounds[Random.randI(mtl_pair->CollideSounds.size())];
    m_sound.clone(randSound, st_Effect, sg_SourceType);
    m_sound.play_at_pos(smart_cast<CPhysicsShellHolder*>(m_object), pos);
}
