////////////////////////////////////////////////////////////////////////////
//	Module 		: sound_collection_storage.h
//	Created 	: 13.10.2005
//  Modified 	: 13.10.2005
//	Author		: Dmitriy Iassenev
//	Description : sound collection storage
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "sound_player.h"
#if defined(__ANDROID__)
#include "copvr/sound_registration_index.hpp"
#endif

class CSoundCollectionStorage
{
public:
    typedef CSoundPlayer::CSoundCollectionParams CSoundCollectionParams;
    typedef CSoundPlayer::CSoundCollection CSoundCollection;
    typedef std::pair<CSoundCollectionParams, CSoundCollection*> SOUND_COLLECTION_PAIR;
    typedef xr_vector<SOUND_COLLECTION_PAIR> OBJECTS;

private:
    OBJECTS m_objects;
#if defined(__ANDROID__)
    copvr::npc_audio::Index m_lookup;
#endif

public:
    virtual ~CSoundCollectionStorage();
    const SOUND_COLLECTION_PAIR& object(const CSoundCollectionParams& params);
};

extern CSoundCollectionStorage* g_sound_collection_storage;

IC CSoundCollectionStorage& sound_collection_storage();

#include "sound_collection_storage_inline.h"
