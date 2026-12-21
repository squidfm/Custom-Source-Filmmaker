//========= Custom Source Filmmaker ============//
//
// Purpose: See sfm_client.h
//
//==============================================//
#include "cbase.h"
#include "c_baseflex.h"
#include "iclientshadowmgr.h"
#include "view.h"
#include "view_shared.h"
#include "viewrender.h"
#include "filesystem.h"
#include "bone_setup.h"
#include "engine/ivmodelinfo.h"
#include "engine/IEngineTrace.h"
#include "engine/IEngineSound.h"
#include "materialsystem/imaterialsystem.h"
#include "materialsystem/itexture.h"
#include "tier0/icommandline.h"
#include "tier1/utlmap.h"
#include "utlbuffer.h"

#include "sfm_client.h"
#include "../../../sfm/session.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

using sfm::Session;
using sfm::DmxElement;

static ConVar sfm_loop( "sfm_loop", "0", FCVAR_ARCHIVE, "Start over when playback reaches the end of the session" );

static inline Vector ToVector( const sfm::Vec3 &v )				{ return Vector( v.x, v.y, v.z ); }
static inline Quaternion ToQuaternion( const sfm::Quat &q )		{ return Quaternion( q.x, q.y, q.z, q.w ); }

static QAngle ToAngles( const sfm::Quat &q )
{
	QAngle a;
	QuaternionAngles( ToQuaternion( q ), a );
	return a;
}

static sfm::Transform FromView( const Vector &origin, const QAngle &angles )
{
	Quaternion q;
	AngleQuaternion( angles, q );
	sfm::Transform t;
	t.pos = sfm::Vec3( origin.x, origin.y, origin.z );
	t.rot = sfm::Quat( q.x, q.y, q.z, q.w );
	return t;
}

//-----------------------------------------------------------------------------
// A model whose pose comes from the session. Deriving from C_BaseFlex means flex
// rules, eyes, material proxies, shadows and flashlights all work as they do in game.
//-----------------------------------------------------------------------------
class C_SFMPuppet : public C_BaseFlex
{
	DECLARE_CLASS( C_SFMPuppet, C_BaseFlex );
public:
	C_SFMPuppet() : m_bVisible( false ), m_bProcedural( false ), m_bMapped( false ) {}

	bool Create( const char *pszModel )
	{
		int nIndex = modelinfo->GetModelIndex( pszModel );
		if ( nIndex == -1 )
			nIndex = modelinfo->RegisterDynamicModel( pszModel, true );
		if ( nIndex == -1 || !InitializeAsClientEntityByIndex( nIndex, RENDER_GROUP_OPAQUE_ENTITY ) )
			return false;
		AddEffects( EF_NOINTERP );
		SetSolid( SOLID_NONE );
		return true;
	}

	void Apply( const sfm::ModelState &m )
	{
		m_bVisible = m.visible;
		m_nSkin = m.skin;
		m_nBody = m.body;
		m_bProcedural = m.proceduralBones;
		m_Bones.SetCount( (int)m.bones.size() );
		for ( int i = 0; i < m_Bones.Count(); ++i )
		{
			m_Bones[i].pos = ToVector( m.bones[i].local.pos );
			m_Bones[i].q = ToQuaternion( m.bones[i].local.rot );
		}

		SetAbsOrigin( ToVector( m.world.pos ) );
		SetAbsAngles( ToAngles( m.world.rot ) );
		if ( m.hasViewTarget )
			m_viewtarget = ToVector( m.viewTarget );

		CStudioHdr *pHdr = GetModelPtr();	// NULL while the model is still loading
		if ( pHdr )
		{
			if ( !m_bMapped )
				MapNames( pHdr, m );
			for ( int i = 0; i < m_FlexMap.Count() && i < (int)m.flexes.size(); ++i )
			{
				if ( m_FlexMap[i] >= 0 )
					m_flexWeight[ m_FlexMap[i] ] = clamp( m.flexes[i].second, 0.0f, 1.0f );
			}
		}

		InvalidateBoneCache();
		MarkShadowDirty( true );
		UpdateVisibility();
	}

	virtual bool ShouldDraw()										{ return m_bVisible && GetModel() != NULL; }
	virtual bool ShouldReceiveProjectedTextures( int flags )		{ return true; }
	virtual ShadowType_t ShadowCastType()							{ return SHADOWS_NONE; }	// session lights cast real ones
	virtual void ProcessSceneEvents( bool bFlexEvents )				{}	// would reset the flex weights
	virtual void UpdateClientSideAnimation()						{}
	virtual void FireEvent( const Vector &, const QAngle &, int, const char * ) {}	// no footsteps from the idle sequence

	virtual void StandardBlendingRules( CStudioHdr *pHdr, Vector pos[], Quaternion q[], float currentTime, int boneMask )
	{
		if ( !pHdr )
			return;
		if ( !m_Bones.Count() )
		{
			BaseClass::StandardBlendingRules( pHdr, pos, q, currentTime, boneMask );
			return;
		}
		for ( int i = 0; i < pHdr->numbones(); ++i )
		{
			int nFrom = i < m_BoneMap.Count() ? m_BoneMap[i] : -1;
			if ( nFrom >= 0 && nFrom < m_Bones.Count() )
			{
				pos[i] = m_Bones[ nFrom ].pos;
				q[i] = m_Bones[ nFrom ].q;
			}
			else
			{
				pos[i] = pHdr->pBone( i )->pos;
				q[i] = pHdr->pBone( i )->quat;
			}
		}
	}

	virtual void BuildTransformations( CStudioHdr *pHdr, Vector *pos, Quaternion q[], const matrix3x4_t &cameraTransform, int boneMask, CBoneBitList &boneComputed )
	{
		// The session already holds the final pose of jigglebones and helper bones,
		// so unless it asks for them they must not be simulated on top.
		if ( !pHdr || !m_Bones.Count() || m_bProcedural )
		{
			BaseClass::BuildTransformations( pHdr, pos, q, cameraTransform, boneMask, boneComputed );
			return;
		}
		for ( int i = 0; i < pHdr->numbones(); ++i )
		{
			if ( !( pHdr->boneFlags( i ) & boneMask ) )
				continue;
			matrix3x4_t local;
			QuaternionMatrix( q[i], pos[i], local );
			int nParent = pHdr->boneParent( i );
			ConcatTransforms( nParent < 0 ? cameraTransform : GetBone( nParent ), local, GetBoneForWrite( i ) );
		}
	}

private:
	struct Bone_t { Vector pos; Quaternion q; };

	void MapNames( CStudioHdr *pHdr, const sfm::ModelState &m )
	{
		m_bMapped = true;

		// Bones by name. The order only matches as long as nobody recompiled the model.
		m_BoneMap.SetCount( pHdr->numbones() );
		int nMissing = 0;
		for ( int i = 0; i < pHdr->numbones(); ++i )
		{
			m_BoneMap[i] = -1;
			for ( int k = 0; k < (int)m.bones.size() && m_BoneMap[i] < 0; ++k )
			{
				int n = ( i + k ) % (int)m.bones.size();		// nearly always hits right away
				if ( !V_stricmp( m.bones[n].name.c_str(), pHdr->pBone( i )->pszName() ) )
					m_BoneMap[i] = n;
			}
			if ( m_BoneMap[i] < 0 )
				++nMissing;
		}
		if ( nMissing == pHdr->numbones() )
		{
			// Unnamed bones: fall back to the order
			for ( int i = 0; i < pHdr->numbones(); ++i )
				m_BoneMap[i] = i < (int)m.bones.size() ? i : -1;
		}
		else if ( nMissing )
		{
			Warning( "SFM: %s has %d bones the session doesn't know, they stay in their default pose\n", m.modelName.c_str(), nMissing );
		}

		m_FlexMap.SetCount( (int)m.flexes.size() );
		for ( int i = 0; i < m_FlexMap.Count(); ++i )
		{
			m_FlexMap[i] = -1;
			for ( int k = 0; k < pHdr->numflexcontrollers() && k < MAXSTUDIOFLEXCTRL; ++k )
			{
				if ( !V_stricmp( pHdr->pFlexcontroller( (LocalFlexController_t)k )->pszName(), m.flexes[i].first.c_str() ) )
					m_FlexMap[i] = k;
			}
		}
		// Controllers the session doesn't mention rest at zero, which isn't 0 on a -1..1 slider
		for ( int k = 0; k < pHdr->numflexcontrollers() && k < MAXSTUDIOFLEXCTRL; ++k )
		{
			mstudioflexcontroller_t *p = pHdr->pFlexcontroller( (LocalFlexController_t)k );
			m_flexWeight[k] = p->max != p->min ? clamp( -p->min / ( p->max - p->min ), 0.0f, 1.0f ) : 0.0f;
		}
	}

	CUtlVector<Bone_t>	m_Bones;
	CUtlVector<int>		m_BoneMap;		// model bone -> session bone
	CUtlVector<int>		m_FlexMap;		// session flex -> model flex controller
	bool				m_bVisible, m_bProcedural, m_bMapped;
};

//-----------------------------------------------------------------------------
// The filmmaker
//-----------------------------------------------------------------------------
class CSFMClientImpl : public CSFMClient, public CAutoGameSystemPerFrame
{
public:
	CSFMClientImpl() : CAutoGameSystemPerFrame( "CSFMClientImpl" ), m_nTime( 0 ), m_flPlayTime( 0 ), m_bOpen( false ), m_bPlaying( false ),
		m_bCamera( true ), m_bModified( false ), m_bDirty( false ), m_bLevel( false ), m_nSoundTime( 0 )
	{
		m_szFile[0] = m_szStatus[0] = '\0';
		V_memset( &m_Render, 0, sizeof( m_Render ) );
	}

	// CSFMClient
	virtual bool		IsOpen() const			{ return m_bOpen; }
	virtual const char	*FileName() const		{ return m_szFile; }
	virtual bool		IsModified() const		{ return m_bModified; }
	virtual Session		&GetSession()			{ return m_Session; }
	virtual int			GetTime() const			{ return m_nTime; }
	virtual bool		IsPlaying() const		{ return m_bPlaying; }
	virtual bool		IsCameraActive() const	{ return m_bOpen && m_bCamera; }
	virtual bool		IsRendering() const		{ return m_Render.active; }
	virtual const char	*Status() const			{ return m_szStatus; }

	virtual bool New( float flSeconds );
	virtual bool Open( const char *pszPath );
	virtual bool Save( const char *pszPath );
	virtual void Close();
	virtual void SetTime( int nTime );
	virtual void Play( bool bPlay );
	virtual void SetCameraActive( bool bActive );
	virtual bool KeyCamera();
	virtual bool StartRender( const char *pszFolder, float flFps, int nSamples, float flShutter );
	virtual void StopRender();

	bool AddModel( const char *pszModel );
	bool AddLight();
	void Changed()		{ m_bModified = true; m_bDirty = true; }
	void SetStatus( PRINTF_FORMAT_STRING const char *pszFormat, ... ) FMTFUNCTION( 2, 3 );

	// CAutoGameSystemPerFrame
	virtual void LevelInitPostEntity()		{ m_bLevel = true; m_bDirty = true; }
	virtual void LevelShutdownPreEntity()	{ StopRender(); Play( false ); ClearScene(); m_bLevel = false; }
	virtual void Shutdown()					{ ClearScene(); }
	virtual void Update( float frametime );

	bool OverrideView( Vector &origin, QAngle &angles, float &fov );
	void OnViewRendered( const CViewSetup &view );

private:
	struct Puppet_t { DmxElement *element; CHandle<C_SFMPuppet> entity; char model[MAX_PATH]; bool used; };
	struct Light_t { DmxElement *element; ClientShadowHandle_t handle; bool used; };

	void ClearScene();
	void SyncScene();
	void SyncLight( const sfm::LightState &l );
	void GotoMap();
	void PlaySounds( int nFrom, int nTo );
	void ReportUnsupported();
	void FinishFrame();
	void WantFrame();
	bool WriteFrame( int nFrame );

	Session				m_Session;
	CUtlVector<Puppet_t> m_Puppets;
	CUtlVector<Light_t>	m_Lights;
	int					m_nTime;
	double				m_flPlayTime;		// seconds, keeps the fractions m_nTime drops
	bool				m_bOpen, m_bPlaying, m_bCamera, m_bModified;
	bool				m_bDirty;			// scene needs to be evaluated again
	bool				m_bLevel;
	int					m_nSoundTime;
	char				m_szFile[MAX_PATH];
	char				m_szStatus[512];

	struct
	{
		bool	active, waiting;	// waiting: the next rendered view shows what was asked for
		int		warmup;				// views to skip first, so textures and shadows can settle
		int		frame, frames, sample, samples;
		float	fps, shutter;
		int		width, height;
		char	folder[MAX_PATH];
		int		resumeTime;
		int		oldQueueMode;
		float	oldFramerate;
	} m_Render;
	CUtlVector<float>	m_Accum;			// linear light, summed over samples
	CUtlVector<unsigned char> m_Pixels;
};

static CSFMClientImpl s_SFM;
CSFMClient *SFM() { return &s_SFM; }

void CSFMClientImpl::SetStatus( const char *pszFormat, ... )
{
	va_list args;
	va_start( args, pszFormat );
	V_vsnprintf( m_szStatus, sizeof( m_szStatus ), pszFormat, args );
	va_end( args );
	Msg( "SFM: %s\n", m_szStatus );
}

bool CSFMClientImpl::New( float flSeconds )
{
	if ( !engine->IsInGame() )
	{
		SetStatus( "Load a map first, a new session is made for the map you are in" );
		return false;
	}
	Close();
	char szMap[MAX_PATH];
	V_FileBase( engine->GetLevelName(), szMap, sizeof( szMap ) );
	m_Session.CreateNew( "session", szMap, sfm::SecondsToTime( clamp( flSeconds, 0.1f, 36000.0f ) ) );
	m_bOpen = true;
	m_bCamera = false;		// there's nothing to see through the camera until it has been placed
	Changed();
	KeyCamera();
	SetStatus( "New %.1f second session on %s", sfm::TimeToSeconds( m_Session.Duration() ), szMap );
	return true;
}

bool CSFMClientImpl::Open( const char *pszPath )
{
	char szFull[MAX_PATH];
	if ( V_IsAbsolutePath( pszPath ) )
		V_strcpy_safe( szFull, pszPath );
	else if ( !g_pFullFileSystem->RelativePathToFullPath( pszPath, "MOD", szFull, sizeof( szFull ) ) )
	{
		SetStatus( "Can't find %s", pszPath );
		return false;
	}

	Close();
	if ( !m_Session.doc.LoadFile( szFull ) || !m_Session.Attach() )
	{
		SetStatus( "Can't open %s: %s", szFull, m_Session.doc.error.c_str() );
		return false;
	}
	V_strcpy_safe( m_szFile, szFull );
	m_bOpen = true;
	m_bCamera = true;
	m_bDirty = true;
	SetStatus( "Opened %s: %d shots, %.1f seconds", V_UnqualifiedFileName( szFull ), (int)m_Session.Shots().size(), sfm::TimeToSeconds( m_Session.Duration() ) );
	GotoMap();
	return true;
}

bool CSFMClientImpl::Save( const char *pszPath )
{
	if ( !m_bOpen )
		return false;
	char szFull[MAX_PATH];
	if ( !pszPath || !*pszPath )
	{
		if ( !m_szFile[0] )
		{
			SetStatus( "This session has no file name yet" );
			return false;
		}
		V_strcpy_safe( szFull, m_szFile );
	}
	else if ( V_IsAbsolutePath( pszPath ) )
	{
		V_strcpy_safe( szFull, pszPath );
	}
	else
	{
		g_pFullFileSystem->CreateDirHierarchy( "elements/sessions", "DEFAULT_WRITE_PATH" );
		char szRelative[MAX_PATH];
		V_sprintf_safe( szRelative, "elements/sessions/%s", pszPath );
		V_MakeAbsolutePath( szFull, sizeof( szFull ), szRelative, engine->GetGameDirectory() );
	}
	V_SetExtension( szFull, ".dmx", sizeof( szFull ) );
	V_FixSlashes( szFull );

	if ( !m_Session.doc.SaveFile( szFull ) )
	{
		SetStatus( "Can't save %s: %s", szFull, m_Session.doc.error.c_str() );
		return false;
	}
	V_strcpy_safe( m_szFile, szFull );
	m_bModified = false;
	SetStatus( "Saved %s", szFull );
	return true;
}

void CSFMClientImpl::Close()
{
	StopRender();
	Play( false );
	ClearScene();
	m_bOpen = m_bModified = false;
	m_nTime = 0;
	m_szFile[0] = '\0';
}

void CSFMClientImpl::SetTime( int nTime )
{
	if ( !m_bOpen || m_Render.active )
		return;
	m_nTime = clamp( nTime, 0, m_Session.Duration() );
	m_flPlayTime = sfm::TimeToSeconds( m_nTime );
	m_nSoundTime = m_nTime;
	m_bDirty = true;
}

void CSFMClientImpl::Play( bool bPlay )
{
	if ( bPlay == m_bPlaying || ( bPlay && ( !m_bOpen || m_Render.active ) ) )
		return;
	if ( bPlay && m_nTime >= m_Session.Duration() )
		SetTime( 0 );
	m_bPlaying = bPlay;
	m_nSoundTime = m_nTime;
	if ( bPlay )
	{
		// Pick up sounds that are already under way
		PlaySounds( -1, m_nTime );
	}
	else if ( engine->IsInGame() )
	{
		enginesound->StopAllSounds( true );
	}
}

void CSFMClientImpl::SetCameraActive( bool bActive )
{
	if ( !m_Render.active )
		m_bCamera = bActive;
}

bool CSFMClientImpl::KeyCamera()
{
	int nShot = m_bOpen ? m_Session.ShotAt( m_nTime ) : -1;
	if ( nShot < 0 || !engine->IsInGame() )
		return false;
	// MainViewOrigin is the camera itself while looking through it, which would key what is already there
	C_BasePlayer *pPlayer = C_BasePlayer::GetLocalPlayer();
	if ( !pPlayer )
		return false;
	if ( !m_Session.KeyCamera( nShot, m_nTime, FromView( pPlayer->EyePosition(), pPlayer->EyeAngles() ), pPlayer->GetFOV() ) )
	{
		SetStatus( "Can't key the camera here" );
		return false;
	}
	Changed();
	SetStatus( "Camera keyed at %.2f s", sfm::TimeToSeconds( m_nTime ) );
	return true;
}

bool CSFMClientImpl::AddModel( const char *pszModel )
{
	int nShot = m_bOpen ? m_Session.ShotAt( m_nTime ) : -1;
	C_BasePlayer *pPlayer = C_BasePlayer::GetLocalPlayer();
	if ( nShot < 0 || !pPlayer )
	{
		SetStatus( "Open a session first" );
		return false;
	}
	char szModel[MAX_PATH];
	V_strcpy_safe( szModel, pszModel );
	V_FixSlashes( szModel, '/' );
	V_SetExtension( szModel, ".mdl", sizeof( szModel ) );

	// Straight from the model cache: the bones have to be in the session right away
	MDLHandle_t h = mdlcache->FindMDL( szModel );
	studiohdr_t *pStudio = h != MDLHANDLE_INVALID && !mdlcache->IsErrorModel( h ) ? mdlcache->GetStudioHdr( h ) : NULL;
	std::vector<sfm::BoneState> bones;
	for ( int i = 0; pStudio && i < pStudio->numbones; ++i )
	{
		const mstudiobone_t *p = pStudio->pBone( i );
		sfm::BoneState b;
		b.name = p->pszName();
		b.local.pos = sfm::Vec3( p->pos.x, p->pos.y, p->pos.z );
		b.local.rot = sfm::Quat( p->quat.x, p->quat.y, p->quat.z, p->quat.w );
		bones.push_back( b );
	}
	if ( h != MDLHANDLE_INVALID )
		mdlcache->Release( h );
	if ( bones.empty() )
	{
		SetStatus( "Can't load %s", szModel );
		return false;
	}

	// Stand it where the player is looking, facing the player
	Vector vecForward;
	pPlayer->EyeVectors( &vecForward );
	trace_t tr;
	UTIL_TraceLine( pPlayer->EyePosition(), pPlayer->EyePosition() + vecForward * MAX_TRACE_LENGTH, MASK_SOLID, pPlayer, COLLISION_GROUP_NONE, &tr );
	DmxElement *e = m_Session.AddModel( nShot, szModel, bones );
	if ( !e )
		return false;
	QAngle angles( 0, pPlayer->EyeAngles().y + 180.0f, 0 );
	m_Session.KeyTransform( nShot, e->Elem( "transform" ), m_nTime, FromView( tr.endpos, angles ) );
	Changed();
	SetStatus( "Added %s (%d bones)", szModel, (int)bones.size() );
	return true;
}

bool CSFMClientImpl::AddLight()
{
	int nShot = m_bOpen ? m_Session.ShotAt( m_nTime ) : -1;
	C_BasePlayer *pPlayer = C_BasePlayer::GetLocalPlayer();
	if ( nShot < 0 || !pPlayer )
	{
		SetStatus( "Open a session first" );
		return false;
	}
	char szName[32];
	V_sprintf_safe( szName, "light%d", (int)m_Session.Lights().size() + 1 );
	DmxElement *e = m_Session.AddLight( nShot, szName );
	if ( !e )
		return false;
	m_Session.KeyTransform( nShot, e->Elem( "transform" ), m_nTime, FromView( pPlayer->EyePosition(), pPlayer->EyeAngles() ) );
	Changed();
	SetStatus( "Added %s where you are standing", szName );
	return true;
}

//-----------------------------------------------------------------------------
// Scene
//-----------------------------------------------------------------------------
void CSFMClientImpl::ClearScene()
{
	FOR_EACH_VEC( m_Puppets, i )
	{
		if ( m_Puppets[i].entity.Get() )
			m_Puppets[i].entity->Release();
	}
	m_Puppets.Purge();
	FOR_EACH_VEC( m_Lights, i )
	{
		g_pClientShadowMgr->DestroyFlashlight( m_Lights[i].handle );
	}
	m_Lights.Purge();
}

void CSFMClientImpl::SyncLight( const sfm::LightState &l )
{
	if ( !l.visible || l.intensity <= 0.0f || l.horizontalFov <= 0.0f || l.verticalFov <= 0.0f )
		return;

	FlashlightState_t state;
	state.m_vecLightOrigin = ToVector( l.world.pos );
	state.m_quatOrientation = ToQuaternion( l.world.rot );
	state.m_NearZ = MAX( l.minDistance, 1.0f );
	state.m_FarZ = MAX( l.maxDistance, state.m_NearZ + 1.0f );
	state.m_fHorizontalFOVDegrees = MIN( l.horizontalFov, 179.0f );
	state.m_fVerticalFOVDegrees = MIN( l.verticalFov, 179.0f );
	state.m_fConstantAtten = l.constantAtten;
	state.m_fLinearAtten = l.linearAtten;
	state.m_fQuadraticAtten = l.quadraticAtten;
	for ( int i = 0; i < 3; ++i )
		state.m_Color[i] = l.color[i] * l.intensity;
	state.m_Color[3] = 0.0f;
	state.m_bEnableShadows = l.castsShadows;
	state.m_flShadowDepthBias = l.shadowDepthBias;
	state.m_flShadowSlopeScaleDepthBias = l.shadowSlopeBias;
	state.m_flShadowFilterSize = l.shadowFilterSize;
	state.m_flShadowAtten = l.shadowAtten;
	state.m_nSpotlightTextureFrame = 0;
	state.m_pSpotlightTexture = materials->FindTexture( l.texture.empty() ? "effects/flashlight001" : l.texture.c_str(), TEXTURE_GROUP_OTHER, false );
	if ( !state.m_pSpotlightTexture || state.m_pSpotlightTexture->IsError() )
		state.m_pSpotlightTexture = materials->FindTexture( "effects/flashlight001", TEXTURE_GROUP_OTHER, false );

	int nSlot = -1;
	FOR_EACH_VEC( m_Lights, i )
	{
		if ( m_Lights[i].element == l.element )
			nSlot = i;
	}
	if ( nSlot < 0 )
	{
		nSlot = m_Lights.AddToTail();
		m_Lights[nSlot].element = l.element;
		m_Lights[nSlot].handle = g_pClientShadowMgr->CreateFlashlight( state );
		g_pClientShadowMgr->SetFlashlightTarget( m_Lights[nSlot].handle, NULL );
		g_pClientShadowMgr->SetFlashlightLightWorld( m_Lights[nSlot].handle, true );
	}
	else
	{
		g_pClientShadowMgr->UpdateFlashlightState( m_Lights[nSlot].handle, state );
	}
	m_Lights[nSlot].used = true;
	g_pClientShadowMgr->UpdateProjectedTexture( m_Lights[nSlot].handle, true );
}

void CSFMClientImpl::SyncScene()
{
	m_Session.Evaluate( m_nTime );

	FOR_EACH_VEC( m_Puppets, i )
		m_Puppets[i].used = false;
	FOR_EACH_VEC( m_Lights, i )
		m_Lights[i].used = false;

	const std::vector<sfm::ModelState> &models = m_Session.Models();
	for ( size_t n = 0; n < models.size(); ++n )
	{
		const sfm::ModelState &m = models[n];
		int nSlot = -1;
		FOR_EACH_VEC( m_Puppets, i )
		{
			if ( m_Puppets[i].element == m.element && !V_stricmp( m_Puppets[i].model, m.modelName.c_str() ) )
				nSlot = i;
		}
		if ( nSlot < 0 )
		{
			nSlot = m_Puppets.AddToTail();
			Puppet_t &p = m_Puppets[nSlot];
			p.element = m.element;
			V_strcpy_safe( p.model, m.modelName.c_str() );
			C_SFMPuppet *pEntity = new C_SFMPuppet;
			if ( pEntity->Create( p.model ) )
			{
				p.entity = pEntity;
			}
			else
			{
				// Stays in the list without an entity, so that it's reported once and not every frame
				pEntity->Release();
				p.entity = NULL;
				Warning( "SFM: can't load %s\n", p.model );
			}
		}
		m_Puppets[nSlot].used = true;
		if ( m_Puppets[nSlot].entity.Get() )
			m_Puppets[nSlot].entity->Apply( m );
	}
	for ( size_t n = 0; n < m_Session.Lights().size(); ++n )
		SyncLight( m_Session.Lights()[n] );

	FOR_EACH_VEC_BACK( m_Puppets, i )
	{
		if ( !m_Puppets[i].used )
		{
			if ( m_Puppets[i].entity.Get() )
				m_Puppets[i].entity->Release();
			m_Puppets.Remove( i );
		}
	}
	FOR_EACH_VEC_BACK( m_Lights, i )
	{
		if ( !m_Lights[i].used )
		{
			g_pClientShadowMgr->DestroyFlashlight( m_Lights[i].handle );
			m_Lights.Remove( i );
		}
	}
}

void CSFMClientImpl::GotoMap()
{
	int nShot = m_Session.ShotAt( m_nTime );
	if ( nShot < 0 )
		return;
	const char *pszWanted = m_Session.Shots()[nShot].mapName.c_str();
	if ( !*pszWanted )
		return;
	char szWanted[MAX_PATH], szCurrent[MAX_PATH] = "";
	V_FileBase( pszWanted, szWanted, sizeof( szWanted ) );
	if ( engine->IsInGame() )
		V_FileBase( engine->GetLevelName(), szCurrent, sizeof( szCurrent ) );
	if ( !V_stricmp( szWanted, szCurrent ) )
		return;

	// The name comes out of a file and ends up in a console command, so only let map names through
	for ( const char *p = szWanted; *p; ++p )
	{
		if ( !V_isalnum( *p ) && *p != '_' && *p != '-' && *p != '.' )
		{
			SetStatus( "The session has an invalid map name" );
			return;
		}
	}
	char szPath[MAX_PATH];
	V_sprintf_safe( szPath, "maps/%s.bsp", szWanted );
	if ( !g_pFullFileSystem->FileExists( szPath, "GAME" ) )
	{
		SetStatus( "This session needs the map %s, which isn't installed", szWanted );
		return;
	}
	char szCommand[MAX_PATH + 16];
	V_sprintf_safe( szCommand, "map %s\n", szWanted );
	engine->ClientCmd_Unrestricted( szCommand );
}

void CSFMClientImpl::PlaySounds( int nFrom, int nTo )
{
	const std::vector<sfm::SoundCue> &cues = m_Session.Sounds();
	for ( size_t i = 0; i < cues.size(); ++i )
	{
		const sfm::SoundCue &c = cues[i];
		if ( c.start <= nFrom || c.start > nTo || c.end <= nTo )
			continue;
		enginesound->PrecacheSound( c.sample.c_str(), true );
		EmitSound_t params;
		params.m_nChannel = CHAN_STATIC;
		params.m_pSoundName = c.sample.c_str();
		params.m_flVolume = clamp( c.volume, 0.0f, 1.0f );
		params.m_SoundLevel = SNDLVL_NONE;
		params.m_nPitch = clamp( c.pitch, 1, 255 );
		// A start time in the past makes the engine skip that much of the sample
		int nSkip = c.offset + ( nTo - c.start );
		if ( nSkip > 0 )
			params.m_flSoundTime = gpGlobals->curtime - (float)sfm::TimeToSeconds( nSkip );
		CLocalPlayerFilter filter;
		C_BaseEntity::EmitSound( filter, SOUND_FROM_LOCAL_PLAYER, params );
	}
}

void CSFMClientImpl::Update( float frametime )
{
	if ( !m_bOpen || !m_bLevel || !engine->IsInGame() )
		return;

	if ( m_Render.active )
	{
		m_bDirty = true;		// WantFrame has set the time
	}
	else if ( m_bPlaying )
	{
		m_flPlayTime += gpGlobals->absoluteframetime;
		int nTime = sfm::SecondsToTime( m_flPlayTime );
		if ( nTime >= m_Session.Duration() )
		{
			if ( sfm_loop.GetBool() )
			{
				m_flPlayTime = 0;
				nTime = 0;
				m_nSoundTime = -1;
			}
			else
			{
				nTime = m_Session.Duration();
				m_nTime = nTime;
				Play( false );
			}
		}
		m_nTime = nTime;
		if ( m_bPlaying )
			PlaySounds( m_nSoundTime, m_nTime );
		m_nSoundTime = m_nTime;
		m_bDirty = true;
	}

	if ( m_bDirty )
	{
		bool bFirst = m_Session.ActiveShot() < 0;
		m_bDirty = false;
		SyncScene();
		if ( bFirst )
			ReportUnsupported();
	}
}

void CSFMClientImpl::ReportUnsupported()
{
	std::map<std::string, int>::const_iterator it;
	for ( it = m_Session.Unsupported().begin(); it != m_Session.Unsupported().end(); ++it )
		Warning( "SFM: this version can't play %s yet\n", it->first.c_str() );
}

bool CSFMClientImpl::OverrideView( Vector &origin, QAngle &angles, float &fov )
{
	if ( !IsCameraActive() || !m_Session.Camera().valid )
		return false;
	const sfm::CameraState &c = m_Session.Camera();
	origin = ToVector( c.world.pos );
	angles = ToAngles( c.world.rot );
	fov = clamp( c.fov, 1.0f, 179.0f );
	return true;
}

//-----------------------------------------------------------------------------
// Rendering to images. One engine frame per sample; a finished frame is the average
// of all its samples in linear light, which gives motion blur.
//-----------------------------------------------------------------------------
bool CSFMClientImpl::StartRender( const char *pszFolder, float flFps, int nSamples, float flShutter )
{
	if ( !m_bOpen || !engine->IsInGame() || m_Render.active )
	{
		SetStatus( "Open a session and wait for its map before rendering" );
		return false;
	}
	Play( false );
	m_Render.fps = clamp( flFps, 1.0f, 1000.0f );
	m_Render.samples = clamp( nSamples, 1, 1024 );
	m_Render.shutter = clamp( flShutter, 0.0f, 1.0f );
	m_Render.frame = m_Render.sample = 0;
	m_Render.frames = MAX( 1, (int)( sfm::TimeToSeconds( m_Session.Duration() ) * m_Render.fps + 0.001 ) );
	m_Render.width = m_Render.height = 0;
	m_Render.warmup = 8;
	m_Render.waiting = false;
	m_Render.resumeTime = m_nTime;
	V_sprintf_safe( m_Render.folder, "renders/%s", pszFolder );
	V_FixSlashes( m_Render.folder );
	g_pFullFileSystem->CreateDirHierarchy( m_Render.folder, "DEFAULT_WRITE_PATH" );

	// Reading pixels back only works in step with drawing them, and everything else that moves
	// (particles, animated materials) has to advance by the length of one sample.
	ConVarRef queue( "mat_queue_mode" ), framerate( "host_framerate" );
	m_Render.oldQueueMode = queue.GetInt();
	m_Render.oldFramerate = framerate.GetFloat();
	queue.SetValue( 0 );
	framerate.SetValue( m_Render.fps * m_Render.samples );

	m_Render.active = true;
	WantFrame();
	SetStatus( "Rendering %d frames to %s", m_Render.frames, m_Render.folder );
	return true;
}

void CSFMClientImpl::StopRender()
{
	if ( !m_Render.active )
		return;
	m_Render.active = false;
	ConVarRef queue( "mat_queue_mode" ), framerate( "host_framerate" );
	queue.SetValue( m_Render.oldQueueMode );
	framerate.SetValue( m_Render.oldFramerate );
	m_Accum.Purge();
	m_Pixels.Purge();
	SetTime( m_Render.resumeTime );
}

void CSFMClientImpl::WantFrame()
{
	double flSample = m_Render.samples > 1 ? ( m_Render.sample + 0.5 ) / m_Render.samples * m_Render.shutter : 0.0;
	m_nTime = MIN( sfm::SecondsToTime( ( m_Render.frame + flSample ) / m_Render.fps ), m_Session.Duration() );
	m_Render.waiting = true;
}

static float s_ToLinear[256];
static void BuildGammaTable()
{
	if ( s_ToLinear[255] > 0.0f )
		return;
	for ( int i = 0; i < 256; ++i )
	{
		float f = i / 255.0f;
		s_ToLinear[i] = f <= 0.04045f ? f / 12.92f : powf( ( f + 0.055f ) / 1.055f, 2.4f );
	}
}

static unsigned char ToGamma( float f )
{
	f = f <= 0.0031308f ? f * 12.92f : 1.055f * powf( f, 1.0f / 2.4f ) - 0.055f;
	return (unsigned char)clamp( (int)( f * 255.0f + 0.5f ), 0, 255 );
}

void CSFMClientImpl::OnViewRendered( const CViewSetup &view )
{
	if ( !m_Render.active || !m_Render.waiting )
		return;
	if ( m_Render.warmup > 0 )
	{
		--m_Render.warmup;
		return;
	}
	m_Render.waiting = false;

	if ( !m_Render.width )
	{
		m_Render.width = view.width;
		m_Render.height = view.height;
		m_Pixels.SetCount( view.width * view.height * 3 );
		m_Accum.SetCount( view.width * view.height * 3 );
		V_memset( m_Accum.Base(), 0, m_Accum.Count() * sizeof( float ) );
	}
	if ( view.width != m_Render.width || view.height != m_Render.height )
	{
		StopRender();
		SetStatus( "Rendering stopped because the window size changed" );
		return;
	}

	CMatRenderContextPtr pRenderContext( materials );
	pRenderContext->ReadPixels( view.x, view.y, view.width, view.height, m_Pixels.Base(), IMAGE_FORMAT_RGB888 );

	if ( m_Render.samples > 1 )
	{
		BuildGammaTable();
		const unsigned char *pFrom = m_Pixels.Base();
		float *pTo = m_Accum.Base();
		for ( int i = 0, n = m_Pixels.Count(); i < n; ++i )
			pTo[i] += s_ToLinear[ pFrom[i] ];
	}

	if ( ++m_Render.sample < m_Render.samples )
	{
		WantFrame();
		return;
	}
	m_Render.sample = 0;
	FinishFrame();
}

void CSFMClientImpl::FinishFrame()
{
	if ( m_Render.samples > 1 )
	{
		float flScale = 1.0f / m_Render.samples;
		for ( int i = 0, n = m_Pixels.Count(); i < n; ++i )
			m_Pixels[i] = ToGamma( m_Accum[i] * flScale );
		V_memset( m_Accum.Base(), 0, m_Accum.Count() * sizeof( float ) );
	}

	if ( !WriteFrame( m_Render.frame ) )
	{
		StopRender();
		SetStatus( "Rendering stopped, can't write to %s (disk full?)", m_Render.folder );
		return;
	}
	if ( ++m_Render.frame < m_Render.frames )
	{
		V_sprintf_safe( m_szStatus, "Rendering frame %d of %d", m_Render.frame + 1, m_Render.frames );
		WantFrame();
		return;
	}
	StopRender();
	SetStatus( "Rendered %d frames to %s", m_Render.frames, m_Render.folder );
}

bool CSFMClientImpl::WriteFrame( int nFrame )
{
	char szPath[MAX_PATH];
	V_sprintf_safe( szPath, "%s/%05d.tga", m_Render.folder, nFrame );

	int w = m_Render.width, h = m_Render.height;
	CUtlBuffer buf( 0, 18 + w * h * 3 );
	unsigned char header[18] = { 0 };
	header[2] = 2;			// uncompressed true color
	header[12] = w & 255;
	header[13] = w >> 8;
	header[14] = h & 255;
	header[15] = h >> 8;
	header[16] = 24;
	header[17] = 0x20;		// first row is the top one
	buf.Put( header, sizeof( header ) );
	for ( int i = 0, n = w * h * 3; i < n; i += 3 )
	{
		unsigned char bgr[3] = { m_Pixels[i + 2], m_Pixels[i + 1], m_Pixels[i] };
		buf.Put( bgr, 3 );
	}
	return g_pFullFileSystem->WriteFile( szPath, "DEFAULT_WRITE_PATH", buf );
}

//-----------------------------------------------------------------------------
// Hooks
//-----------------------------------------------------------------------------
bool SFM_OverrideView( Vector &origin, QAngle &angles, float &fov )	{ return s_SFM.OverrideView( origin, angles, fov ); }
bool SFM_HideViewModel()											{ return s_SFM.IsOpen(); }
void SFM_OnViewRendered( const CViewSetup &view )					{ s_SFM.OnViewRendered( view ); }

int SFM_ShadowDepthTextureCount( int nDefault )
{
	// One texture per light that casts shadows. The original SFM stopped at 8.
	return clamp( CommandLine()->ParmValue( "-sfm_maxshadowedlights", 32 ), 1, 512 );
}

//-----------------------------------------------------------------------------
// Console commands
//-----------------------------------------------------------------------------
CON_COMMAND( sfm_new, "sfm_new [seconds]: start a new session on the current map" )
{
	SFM()->New( args.ArgC() > 1 ? V_atof( args[1] ) : 60.0f );
}

CON_COMMAND( sfm_open, "sfm_open <file.dmx>: open a session" )
{
	if ( args.ArgC() < 2 )
		Msg( "Usage: sfm_open <file.dmx>\n" );
	else
		SFM()->Open( args.ArgC() == 2 ? args[1] : args.ArgS() );
}

CON_COMMAND( sfm_save, "sfm_save [name]: save the session" )
{
	SFM()->Save( args.ArgC() > 1 ? args[1] : NULL );
}

CON_COMMAND( sfm_close, "Close the session without saving" )
{
	SFM()->Close();
}

CON_COMMAND( sfm_play, "Play or pause" )
{
	SFM()->Play( !SFM()->IsPlaying() );
}

CON_COMMAND( sfm_seek, "sfm_seek <seconds>" )
{
	if ( args.ArgC() > 1 )
		SFM()->SetTime( sfm::SecondsToTime( V_atof( args[1] ) ) );
}

CON_COMMAND( sfm_camera, "Switch between the session camera and flying around" )
{
	SFM()->SetCameraActive( !SFM()->IsCameraActive() );
}

CON_COMMAND( sfm_key_camera, "Key the session camera at the current time from where you are" )
{
	SFM()->KeyCamera();
}

CON_COMMAND( sfm_addmodel, "sfm_addmodel <models/x.mdl>: put a model where you are looking" )
{
	if ( args.ArgC() < 2 )
		Msg( "Usage: sfm_addmodel <models/x.mdl>\n" );
	else
		s_SFM.AddModel( args[1] );
}

CON_COMMAND( sfm_addlight, "Put a shadow casting light where you are, shining where you look" )
{
	s_SFM.AddLight();
}

CON_COMMAND( sfm_render, "sfm_render <name> [fps] [motion blur samples] [shutter 0-1]: write the session as images to renders/<name>" )
{
	if ( args.ArgC() < 2 )
	{
		Msg( "Usage: sfm_render <name> [fps] [motion blur samples] [shutter 0-1]\n" );
		return;
	}
	// a plain name: this must not be able to write outside the renders folder
	for ( const char *p = args[1]; *p; ++p )
	{
		if ( !V_isalnum( *p ) && *p != '_' && *p != '-' )
		{
			Msg( "The name can only use letters, numbers, - and _\n" );
			return;
		}
	}
	SFM()->StartRender( args[1], args.ArgC() > 2 ? V_atof( args[2] ) : 24.0f, args.ArgC() > 3 ? V_atoi( args[3] ) : 1,
		args.ArgC() > 4 ? V_atof( args[4] ) : 0.5f );
}

CON_COMMAND( sfm_stoprender, "Stop rendering" )
{
	SFM()->StopRender();
}

// Not CON_COMMAND, which would declare a function called sfm next to the namespace
static ConCommand s_ToggleCommand( "sfm", SFM_TogglePanel, "Show or hide the filmmaker window" );
