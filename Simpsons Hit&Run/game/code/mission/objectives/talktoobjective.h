//=============================================================================
// Copyright (C) 2002 Radical Entertainment Ltd.  All rights reserved.
//
// File:        talktoobjective.h
//
// Description: Blahblahblah
//
// History:     29/08/2002 + Created -- Cary Brisebois
//
//=============================================================================

#ifndef TALKTOOBJECTIVE_H
#define TALKTOOBJECTIVE_H

//========================================
// Nested Includes
//========================================
#include <mission/objectives/missionobjective.h>

#include <render/enums/renderenums.h>

#include <presentation/gui/utility/hudmap.h>
#include <input/inputmanager.h>
//========================================
// Forward References
//========================================
class Character;
class EventLocator;
class AnimatedIcon;

//=============================================================================
//
// Synopsis:    Blahblahblah
//
//=============================================================================

class TalkToObjective : public MissionObjective, public IHudMapIconLocator
{
public:
    enum { MAX_CHARACTER_NAME = 64 };
    enum IconType { EXCLAMATION, GIFT, DOOR };

    TalkToObjective();
    virtual ~TalkToObjective();

    static float GetDefaultTriggerRadius();
    static void SetDefaultTriggerRadius( float rad );
    static float GetDefaultYOffset();
    static void SetDefaultYOffset( float yOffset );
    static IconType GetDefaultIconType();
    static void SetDefaultIconType( IconType type );
    static bool GetOverrideScriptValues();
    static void SetOverrideScriptValues( bool overrideValues );

    virtual void HandleEvent( EventEnum id, void* pEventData );

    void SetTalkToTarget( const char* name, IconType type, float yOffset, float rad );
    const char* GetCharacterName() const { return mCharacterName; }
    float GetTriggerRadius() const { return mTriggerRadius; }

    //Interface for IHudMapIconLocator
    void GetPosition( rmt::Vector* currentLoc );
    void GetHeading( rmt::Vector* heading );


protected:
    virtual void OnInitialize();
    virtual void OnFinalize();
    virtual void OnUpdate( unsigned int elapsedTime );

    PathStruct mArrowPath;

private:
    char mCharacterName[MAX_CHARACTER_NAME];
    Character* mTalkToTarget;
    int mHudMapIconID;
    EventLocator* mEvtLoc;

    AnimatedIcon* mAnimatedIcon;
    IconType mIconType;
    float mYOffset;
    float mTriggerRadius;

    RenderEnums::LayerEnum mRenderLayer;
    
    bool mIsDisabled;

    int mActionID;

    //Prevent wasteful constructor creation.
    TalkToObjective( const TalkToObjective& talktoobjective );
    TalkToObjective& operator=( const TalkToObjective& talktoobjective );

	Input::ActiveState m_PrevActiveGameState;

    static float sDefaultTriggerRadius;
    static float sDefaultYOffset;
    static IconType sDefaultIconType;
    static bool sOverrideScriptValues;
};


#endif //TALKTOOBJECTIVE_H
