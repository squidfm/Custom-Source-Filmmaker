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
#include "materialsystem/imaterial.h"
#include "tier1/utlmap.h"
#include "tier1/callqueue.h"
#include "steam/steam_api.h"
#include "utlbuffer.h"

#include "sfm_client.h"
#include <set>
#include "../../../sfm/vtx.h"
#include "sfm_ui.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

using sfm::Session;
using sfm::DmxElement;
using sfm::Transform;

static ConVar sfm_debug_materials( "sfm_debug_materials", "0", 0, "1: say how many materials of models are replaced. 2: replace them with nothing, as a test" );
static ConVar sfm_mountsfm( "sfm_mountsfm", "1", FCVAR_ARCHIVE, "Use the models, materials and scripts of an installed original Source Filmmaker" );
static ConVar sfm_loop( "sfm_loop", "0", FCVAR_ARCHIVE, "Start over when playback reaches the end of the session" );

//-----------------------------------------------------------------------------
// Materials of a model that the session changes. The model's own ones stay as they are for
// everybody else, so this makes copies: of the materials, and of the lists that name them.
//-----------------------------------------------------------------------------
static KeyValues *LoadVmt( const char *pszMaterial )
{
	char szPath[MAX_PATH];
	V_sprintf_safe( szPath, "materials/%s.vmt", pszMaterial );
	KeyValues *pKeys = new KeyValues( "vmt" );
	if ( !pKeys->LoadFromFile( g_pFullFileSystem, szPath, "GAME" ) )
	{
		pKeys->deleteThis();
		return NULL;
	}
	// A patch is another material with changes
	for ( int nDepth = 0; nDepth < 10 && !V_stricmp( pKeys->GetName(), "patch" ); ++nDepth )
	{
		KeyValues *pBase = new KeyValues( "vmt" );
		if ( !pBase->LoadFromFile( g_pFullFileSystem, pKeys->GetString( "include" ), "GAME" ) )
		{
			pBase->deleteThis();
			break;
		}
		static const char *sections[] = { "replace", "insert" };
		KeyValues *pInto = pBase;
		if ( !V_stricmp( pBase->GetName(), "patch" ) )
			pInto = pBase->FindKey( "insert", true );
		for ( int i = 0; i < ARRAYSIZE( sections ); ++i )
		{
			KeyValues *pFrom = pKeys->FindKey( sections[i] );
			for ( KeyValues *p = pFrom ? pFrom->GetFirstSubKey() : NULL; p; p = p->GetNextKey() )
			{
				KeyValues *pOld = pInto->FindKey( p->GetName() );
				if ( pOld )
				{
					pInto->RemoveSubKey( pOld );
					pOld->deleteThis();
				}
				pInto->AddSubKey( p->MakeCopy() );
			}
		}
		pKeys->deleteThis();
		pKeys = pBase;
	}
	return pKeys;
}

// Its path if a model asks for a material of this name
static std::string ModelMaterial( studiohdr_t *pStudio, int nTexture )
{
	std::string name = pStudio->pTexture( nTexture )->pszName(), first;
	for ( int i = 0; i < pStudio->numcdtextures; ++i )
	{
		std::string path = std::string( pStudio->pCdtexture( i ) ) + name;
		std::replace( path.begin(), path.end(), '\\', '/' );
		while ( !path.empty() && path[0] == '/' )
			path.erase( 0, 1 );
		if ( first.empty() )
			first = path;
		if ( g_pFullFileSystem->FileExists( ( "materials/" + path + ".vmt" ).c_str(), "GAME" ) )
			return path;
	}
	return first;
}

class CSFMMaterials
{
public:
	~CSFMMaterials()
	{
		for ( size_t i = 0; i < m_Materials.size(); ++i )
			Drop( m_Materials[i].material );
	}

	void Update( const std::vector<DmxElement *> &elements )
	{
		while ( m_Materials.size() > elements.size() )
		{
			Drop( m_Materials.back().material );
			m_Materials.pop_back();
		}
		m_Materials.resize( elements.size() );
		for ( size_t i = 0; i < elements.size(); ++i )
		{
			// Compared as text: they can be animated like everything else
			std::string state = elements[i] ? Describe( elements[i] ) : "";
			Material_t &m = m_Materials[i];
			if ( state == m.state )
				continue;
			m.state = state;
			KeyValues *pKeys = elements[i] ? LoadVmt( elements[i]->Str( "mtlName" ).c_str() ) : NULL;
			if ( !pKeys )
			{
				if ( elements[i] )
					Warning( "SFM: there is no material %s\n", elements[i]->Str( "mtlName" ).c_str() );
				Drop( m.material );
				m.material = NULL;
				continue;
			}
			AddValues( elements[i], pKeys );
			// Made anew whenever something changes: changing a material in place doesn't reach
			// everything (flags, textures), and a new one costs little
			Drop( m.material );
			m.shader = pKeys->GetName();
			static int s_nCount;
			char szName[64];
			V_sprintf_safe( szName, "sfm/override%d", ++s_nCount );
			m.material = materials->CreateMaterial( szName, pKeys );	// owns the keys
			if ( m.material )
				m.material->AddRef();
			if ( sfm_debug_materials.GetBool() )
				Msg( "SFM: made %s from %s (%s)\n", szName, elements[i]->Str( "mtlName" ).c_str(), m.shader.c_str() );
		}
	}

	// The engine is given lists of its own, out of a ring: with queued rendering they are read
	// after the drawing call has returned, so they have to stay as they are for a while.
	void Apply( DrawModelState_t &state )
	{
		studiohwdata_t *pFrom = state.m_pStudioHWData;
		if ( !pFrom || m_Materials.empty() )
			return;
		size_t nSize = sizeof( studiohwdata_t ) + pFrom->m_NumLODs * sizeof( studioloddata_t );
		for ( int i = 0; i < pFrom->m_NumLODs; ++i )
			nSize += pFrom->m_pLODs[i].numMaterials * sizeof( IMaterial * );
		static std::vector<char> s_Ring[4096];
		static int s_nRing;
		std::vector<char> &buf = s_Ring[ s_nRing++ & 4095 ];
		buf.resize( nSize );
		studiohwdata_t *pTo = (studiohwdata_t *)buf.data();
		*pTo = *pFrom;
		pTo->m_pLODs = (studioloddata_t *)( pTo + 1 );
		IMaterial **ppNext = (IMaterial **)( pTo->m_pLODs + pFrom->m_NumLODs );
		int nSwapped = 0, nAll = 0;
		IMaterial *pEmpty = sfm_debug_materials.GetInt() == 2 ? materials->FindMaterial( "debug/debugempty", TEXTURE_GROUP_OTHER ) : NULL;
		for ( int i = 0; i < pFrom->m_NumLODs; ++i )
		{
			pTo->m_pLODs[i] = pFrom->m_pLODs[i];
			pTo->m_pLODs[i].ppMaterials = ppNext;
			for ( int k = 0; k < pFrom->m_pLODs[i].numMaterials; ++k, ++nAll )
			{
				IMaterial *pOverride = k < (int)m_Materials.size() ? m_Materials[k].material : NULL;
				if ( pOverride && pEmpty )
					pOverride = pEmpty;
				nSwapped += pOverride != NULL;
				*ppNext++ = pOverride ? pOverride : pFrom->m_pLODs[i].ppMaterials[k];
			}
		}
		state.m_pStudioHWData = pTo;
		if ( sfm_debug_materials.GetBool() )
		{
			static float s_flNext;
			if ( gpGlobals->realtime > s_flNext )
			{
				s_flNext = gpGlobals->realtime + 2.0f;
				Msg( "SFM: drawing with %d of %d materials replaced\n", nSwapped, nAll );
			}
		}
	}
	void Restore( DrawModelState_t &state ) {}

private:
	struct Material_t { std::string state, shader; IMaterial *material; Material_t() : material( NULL ) {} };

	static void Release( IMaterial *p )
	{
		p->DecrementReferenceCount();
		p->DeleteIfUnreferenced();
	}
	static void Drop( IMaterial *p )
	{
		if ( !p )
			return;
		CMatRenderContextPtr pRenderContext( materials );
		ICallQueue *pQueue = pRenderContext->GetCallQueue();
		if ( pQueue )
			pQueue->QueueCall( &CSFMMaterials::Release, p );
		else
			Release( p );
	}

	static std::string Value( const sfm::DmxAttr &a )
	{
		char sz[128];
		if ( a.type == sfm::DMX_STRING )
			return a.strings[0];
		if ( a.type == sfm::DMX_FLOAT )
			V_sprintf_safe( sz, "%g", a.floats[0] );
		else if ( a.type == sfm::DMX_INT || a.type == sfm::DMX_BOOL )
			V_sprintf_safe( sz, "%d", a.ints[0] );
		else if ( a.type == sfm::DMX_COLOR )
			V_sprintf_safe( sz, "{%d %d %d}", a.ints[0], a.ints[1], a.ints[2] );
		else if ( a.type == sfm::DMX_VECTOR2 )
			V_sprintf_safe( sz, "[%g %g]", a.floats[0], a.floats[1] );
		else if ( a.type == sfm::DMX_VECTOR3 )
			V_sprintf_safe( sz, "[%g %g %g]", a.floats[0], a.floats[1], a.floats[2] );
		else if ( a.type == sfm::DMX_VECTOR4 )
			V_sprintf_safe( sz, "[%g %g %g %g]", a.floats[0], a.floats[1], a.floats[2], a.floats[3] );
		else
			return "";
		return sz;
	}
	static std::string Describe( const DmxElement *e )
	{
		std::string s = e->Str( "mtlName" );
		for ( size_t i = 0; i < e->attrs.size(); ++i )
		{
			if ( e->attrs[i].name[0] == '$' )
				s += "\n" + e->attrs[i].name + " " + Value( e->attrs[i] );
		}
		return s + "\n";
	}
	static void AddValues( const DmxElement *e, KeyValues *pKeys )
	{
		for ( size_t i = 0; i < e->attrs.size(); ++i )
		{
			const sfm::DmxAttr &a = e->attrs[i];
			if ( a.name[0] == '$' )
				pKeys->SetString( a.name.c_str(), Value( a ).c_str() );
		}
	}

	std::vector<Material_t> m_Materials;
};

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
		SFM_PrepareModel( pszModel );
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
		m_Materials.Update( m.element->Elems( "materials" ) );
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

	virtual void OnDrawModelState( DrawModelState_t &state )		{ m_Materials.Apply( state ); }
	virtual void OnDrawModelDone( DrawModelState_t &state )			{ m_Materials.Restore( state ); }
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

	// Poses in the world straight from the session, without waiting for the next frame
	bool BoneWorld( const sfm::ModelState &m, int nBone, Transform &parent, Transform &world )
	{
		CStudioHdr *pHdr = GetModelPtr();
		if ( !pHdr || !m_bMapped || nBone < 0 || nBone >= pHdr->numbones() )
			return false;
		int chain[ MAXSTUDIOBONES ], n = 0;
		for ( int i = nBone; i >= 0 && n < MAXSTUDIOBONES; i = pHdr->boneParent( i ) )
			chain[ n++ ] = i;
		world = m.world;
		while ( n-- > 0 )
		{
			parent = world;
			int nFrom = m_BoneMap[ chain[n] ];
			Transform local;
			if ( nFrom >= 0 && nFrom < (int)m.bones.size() )
				local = m.bones[ nFrom ].local;
			else
			{
				const mstudiobone_t *p = pHdr->pBone( chain[n] );
				local.pos = sfm::Vec3( p->pos.x, p->pos.y, p->pos.z );
				local.rot = sfm::Quat( p->quat.x, p->quat.y, p->quat.z, p->quat.w );
			}
			world = sfm::Concat( parent, local );
		}
		return true;
	}

	int StudioBone( int nSessionBone ) const
	{
		for ( int i = 0; i < m_BoneMap.Count(); ++i )
		{
			if ( m_BoneMap[i] == nSessionBone )
				return i;
		}
		return -1;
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
	CSFMMaterials		m_Materials;
};

//-----------------------------------------------------------------------------
// The filmmaker
//-----------------------------------------------------------------------------
class CSFMClientImpl : public CSFMClient, public CAutoGameSystemPerFrame
{
public:
	CSFMClientImpl() : CAutoGameSystemPerFrame( "CSFMClientImpl" ), m_nTime( 0 ), m_flPlayTime( 0 ), m_bOpen( false ), m_bPlaying( false ),
		m_bModified( false ), m_bDirty( false ), m_bLevel( false ), m_bPlaceCameras( false ), m_bReported( false ), m_nSoundTime( 0 ), m_flNewSeconds( 0 )
	{
		m_szFile[0] = m_szStatus[0] = m_szNewMap[0] = '\0';
		V_memset( &m_Render, 0, sizeof( m_Render ) );
	}

	// CSFMClient
	virtual bool		IsOpen() const			{ return m_bOpen; }
	virtual const char	*FileName() const		{ return m_szFile; }
	virtual bool		IsModified() const		{ return m_bModified; }
	virtual Session		&GetSession()			{ return m_Session; }
	virtual bool		HasWorld() const		{ return m_bLevel && engine->IsInGame(); }
	virtual int			GetTime() const			{ return m_nTime; }
	virtual bool		IsPlaying() const		{ return m_bPlaying; }
	virtual bool		IsRendering() const		{ return m_Render.active; }
	virtual const char	*Status() const			{ return m_szStatus; }
	virtual void		Changed()				{ m_bModified = true; m_bDirty = true; }

	virtual bool New( const char *pszMap, float flSeconds );
	virtual bool Open( const char *pszPath );
	virtual bool Save( const char *pszPath );
	virtual void Close();
	virtual void SetTime( int nTime );
	virtual void Play( bool bPlay );
	virtual bool AddModel( const char *pszModel, const Vector &origin, const QAngle &angles );
	virtual bool ModelSequences( const DmxElement *pModel, std::vector<std::string> &names );
	virtual bool ImportSequence( DmxElement *pModel, int nSequence );
	virtual bool ImportAnimation( DmxElement *pModel, const char *pszPath );
	virtual bool AddOverrideMaterials( DmxElement *pModel );
	virtual const std::vector<std::string> &Scripts();
	virtual bool RunScript( const char *pszName );
	virtual bool StartRender( const char *pszFolder, int nWidth, int nHeight, float flFps, int nSamples, float flShutter );
	virtual void StopRender();
	virtual void SetStatus( PRINTF_FORMAT_STRING const char *pszFormat, ... ) FMTFUNCTION( 2, 3 );
	virtual bool ControlWorld( const sfm::Control &c, Transform &parent, Transform &world );
	virtual bool ModelBones( const DmxElement *pModel, std::vector<Bone_t> &bones );
	virtual bool ModelBounds( const DmxElement *pModel, Vector &mins, Vector &maxs );

	// CAutoGameSystemPerFrame
	virtual bool Init();
	virtual void LevelInitPostEntity();
	virtual void LevelShutdownPreEntity()	{ StopRender(); Play( false ); ClearScene(); m_bLevel = false; }
	virtual void Shutdown()					{ ClearScene(); }
	virtual void Update( float frametime );

	int  GetViews( SFMView_t *pViews );
	void OnViewRendered( const CViewSetup &view );

private:
	struct Puppet_t { DmxElement *element; CHandle<C_SFMPuppet> entity; char model[MAX_PATH]; bool used; };
	struct Light_t { DmxElement *element; ClientShadowHandle_t handle; bool used; };

	void Create( const char *pszMap, float flSeconds );
	void ClearScene();
	void SyncScene();
	void SyncLight( const sfm::LightState &l );
	bool GotoMap( const char *pszMap );
	void PlaceCameras();
	C_SFMPuppet *FindPuppet( const DmxElement *pModel, const sfm::ModelState **ppState );
	void PlaySounds( int nFrom, int nTo );
	void ReportUnsupported();
	void FinishFrame();
	void WantFrame();
	bool Import( DmxElement *pModel, const sfm::AnimClip &clip, const char *pszWhat );
	bool WriteFrame( int nFrame );

	Session				m_Session;
	CUtlVector<Puppet_t> m_Puppets;
	CUtlVector<Light_t>	m_Lights;
	int					m_nTime;
	double				m_flPlayTime;		// seconds, keeps the fractions m_nTime drops
	bool				m_bOpen, m_bPlaying, m_bModified;
	bool				m_bDirty;			// scene needs to be evaluated again
	bool				m_bLevel;
	bool				m_bPlaceCameras;	// put the cameras somewhere sensible once the map is there
	bool				m_bReported;
	int					m_nSoundTime;
	float				m_flNewSeconds;
	char				m_szNewMap[MAX_PATH];	// a new session is waiting for this map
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
		int		windowWidth, windowHeight;	// to go back to, if the pictures are larger than the window
		int		oldQueueMode;
		float	oldFramerate;
	} m_Render;
	std::vector<std::string> m_Scripts;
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

bool CSFMClientImpl::New( const char *pszMap, float flSeconds )
{
	char szMap[MAX_PATH], szCurrent[MAX_PATH] = "";
	V_FileBase( pszMap, szMap, sizeof( szMap ) );
	if ( HasWorld() )
		V_FileBase( engine->GetLevelName(), szCurrent, sizeof( szCurrent ) );
	Close();
	if ( !V_stricmp( szMap, szCurrent ) )
	{
		Create( szMap, flSeconds );
		PlaceCameras();
		return true;
	}
	V_strcpy_safe( m_szNewMap, szMap );
	m_flNewSeconds = flSeconds;
	if ( GotoMap( szMap ) )
	{
		SetStatus( "Loading %s", szMap );
		return true;
	}
	m_szNewMap[0] = '\0';
	return false;
}

void CSFMClientImpl::Create( const char *pszMap, float flSeconds )
{
	m_Session.CreateNew( "session", pszMap, sfm::SecondsToTime( clamp( flSeconds, 0.1f, 36000.0f ) ) );
	SFMEd()->Reset();
	m_bOpen = true;
	m_bDirty = true;
	m_bModified = false;
	SetStatus( "New session on %s", pszMap );
}

void CSFMClientImpl::LevelInitPostEntity()
{
	m_bLevel = true;
	m_bDirty = true;
	if ( m_szNewMap[0] )
	{
		Create( m_szNewMap, m_flNewSeconds );
		m_szNewMap[0] = '\0';
		m_bPlaceCameras = true;
	}
}

// Starts the work cameras, and the camera of a new session, where the map maker put the intro camera or a player
void CSFMClientImpl::PlaceCameras()
{
	m_bPlaceCameras = false;
	C_BasePlayer *pPlayer = C_BasePlayer::GetLocalPlayer();
	if ( !pPlayer )
		return;
	Vector origin = pPlayer->EyePosition();
	QAngle angles = pPlayer->EyeAngles();
	angles.z = 0;
	for ( int i = 0; i < SFM_MAX_VIEWS; ++i )
	{
		SFMEd()->viewports[i].workOrigin = origin;
		SFMEd()->viewports[i].workAngles = angles;
	}
	if ( m_bOpen && !m_szFile[0] && !m_bModified )
	{
		m_Session.KeyCamera( 0, 0, FromView( origin, angles ), 60.0f );
		m_Session.ClearUndo();
		m_bDirty = true;
	}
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
	m_Session.ClearUndo();
	SFMEd()->Reset();
	V_strcpy_safe( m_szFile, szFull );
	m_bOpen = true;
	m_bDirty = true;
	m_bReported = false;
	SetStatus( "Opened %s: %d shots, %.1f seconds", V_UnqualifiedFileName( szFull ), (int)m_Session.Shots().size(), sfm::TimeToSeconds( m_Session.Duration() ) );
	if ( !m_Session.Shots().empty() )
		GotoMap( m_Session.Shots()[0].mapName.c_str() );
	m_bPlaceCameras = true;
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
	m_flPlayTime = 0;
	m_szFile[0] = m_szNewMap[0] = '\0';
	SFMEd()->Reset();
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

// Bones as an animation of the model has them
static void SequencePose( CStudioHdr &hdr, int nSequence, float flCycle, std::vector<Transform> &pose )
{
	float poseparam[ MAXSTUDIOPOSEPARAM ];
	for ( int i = 0; i < MAXSTUDIOPOSEPARAM; ++i )
		poseparam[i] = 0.5f;
	Vector pos[ MAXSTUDIOBONES ];
	Quaternion q[ MAXSTUDIOBONES ];
	IBoneSetup setup( &hdr, BONE_USED_BY_ANYTHING, poseparam );
	setup.InitPose( pos, q );
	setup.AccumulatePose( pos, q, nSequence, flCycle, 1.0f, 0.0f, NULL );
	pose.resize( hdr.numbones() );
	for ( int i = 0; i < hdr.numbones(); ++i )
	{
		pose[i].pos = sfm::Vec3( pos[i].x, pos[i].y, pos[i].z );
		pose[i].rot = sfm::Quat( q[i].x, q[i].y, q[i].z, q[i].w );
	}
}

//-----------------------------------------------------------------------------
// Models from SFM's Workshop are mostly MDL version 49. Their .vtx has longer strip group
// headers than TF2's engine reads (see vtx.h), which crashes it as soon as such a model with
// faces is drawn. A copy in the old form goes into mod_sfm/converted, which is searched first.
//-----------------------------------------------------------------------------
static const char *CONVERTED = "converted";

void SFM_PrepareModel( const char *pszModel )
{
	static std::set<std::string> s_Done;		// once a run, so a changed model is taken anew next time
	if ( !pszModel || !*pszModel || !s_Done.insert( pszModel ).second )
		return;

	char szFull[MAX_PATH];
	if ( !g_pFullFileSystem->RelativePathToFullPath( pszModel, "GAME", szFull, sizeof( szFull ) ) )
		return;
	FileHandle_t h = g_pFullFileSystem->Open( szFull, "rb" );
	if ( !h )
		return;
	int header[2] = { 0, 0 };
	g_pFullFileSystem->Read( header, sizeof( header ), h );
	g_pFullFileSystem->Close( h );
	if ( header[1] < 49 )
		return;

	// The .vtx next to that .mdl, not one found anywhere: an earlier copy of ours comes first
	char szBase[MAX_PATH], szModelBase[MAX_PATH];
	V_StripExtension( szFull, szBase, sizeof( szBase ) );
	V_StripExtension( pszModel, szModelBase, sizeof( szModelBase ) );
	std::string from = std::string( szBase ) + ".dx90.vtx";
	CUtlBuffer in;
	if ( !g_pFullFileSystem->ReadFile( from.c_str(), NULL, in ) )
		return;
	std::vector<unsigned char> out;
	if ( !sfm::ConvertVtx( in.Base(), in.TellPut(), true, out ) )
		return;

	char szTo[MAX_PATH], szDir[MAX_PATH];
	V_snprintf( szTo, sizeof( szTo ), "%s/%s/%s.dx90.vtx", engine->GetGameDirectory(), CONVERTED, szModelBase );
	V_FixSlashes( szTo );
	V_ExtractFilePath( szTo, szDir, sizeof( szDir ) );
	g_pFullFileSystem->CreateDirHierarchy( szDir, NULL );
	CUtlBuffer buf( out.data(), (int)out.size(), CUtlBuffer::READ_ONLY );
	if ( g_pFullFileSystem->WriteFile( szTo, NULL, buf ) )
		Msg( "SFM: %s is from the newer model compiler; using a copy of its meshes TF2's engine can read\n", pszModel );
	else
		Warning( "SFM: couldn't write %s; %s may not draw\n", szTo, pszModel );
}

// Straight from the model cache, whether or not the model is in the scene already
class CSFMStudioModel
{
public:
	explicit CSFMStudioModel( const char *pszModel ) : m_pStudio( NULL )
	{
		SFM_PrepareModel( pszModel );
		m_h = mdlcache->FindMDL( pszModel );
		if ( m_h != MDLHANDLE_INVALID && !mdlcache->IsErrorModel( m_h ) )
			m_pStudio = mdlcache->GetStudioHdr( m_h );
	}
	~CSFMStudioModel()
	{
		if ( m_h != MDLHANDLE_INVALID )
			mdlcache->Release( m_h );
	}
	studiohdr_t *Get() const { return m_pStudio; }
private:
	MDLHandle_t	m_h;
	studiohdr_t	*m_pStudio;
};

static bool GetModelInfo( const std::string &modelName, sfm::ModelInfo &info )
{
	CSFMStudioModel model( modelName.c_str() );
	studiohdr_t *pStudio = model.Get();
	if ( !pStudio )
		return false;
	for ( int i = 0; i < pStudio->numbones; ++i )
	{
		const mstudiobone_t *p = pStudio->pBone( i );
		Transform t;
		t.pos = sfm::Vec3( p->pos.x, p->pos.y, p->pos.z );
		t.rot = sfm::Quat( p->quat.x, p->quat.y, p->quat.z, p->quat.w );
		info.bones.push_back( p->pszName() );
		info.parents.push_back( p->parent );
		info.bind.push_back( t );
	}
	for ( int i = 0; i < pStudio->numlocalattachments; ++i )
	{
		const mstudioattachment_t *p = pStudio->pLocalAttachment( i );
		sfm::ModelInfo::Attachment a;
		Vector pos;
		Quaternion q;
		MatrixAngles( p->local, q, pos );
		a.name = p->pszName();
		a.bone = p->localbone;
		a.local.pos = sfm::Vec3( pos.x, pos.y, pos.z );
		a.local.rot = sfm::Quat( q.x, q.y, q.z, q.w );
		info.attachments.push_back( a );
	}
	for ( int i = 0; i < pStudio->numbodyparts; ++i )
	{
		const mstudiobodyparts_t *p = pStudio->pBodypart( i );
		sfm::ModelInfo::BodyPart b;
		b.name = p->pszName();
		b.base = p->base;
		b.count = p->nummodels;
		info.bodyParts.push_back( b );
	}
	info.skins = pStudio->numskinfamilies;
	return true;
}

bool CSFMClientImpl::AddModel( const char *pszModel, const Vector &origin, const QAngle &angles )
{
	int nShot = m_bOpen ? m_Session.ShotAt( m_nTime ) : -1;
	if ( nShot < 0 )
	{
		SetStatus( "Create or open a session first" );
		return false;
	}
	char szModel[MAX_PATH];
	V_strcpy_safe( szModel, pszModel );
	V_FixSlashes( szModel, '/' );
	V_SetExtension( szModel, ".mdl", sizeof( szModel ) );

	CSFMStudioModel model( szModel );
	studiohdr_t *pStudio = model.Get();
	std::vector<sfm::BoneState> bones;
	std::vector<sfm::FlexInfo> flexes;
	if ( pStudio )
	{
		for ( int i = 0; i < pStudio->numbones; ++i )
		{
			const mstudiobone_t *p = pStudio->pBone( i );
			sfm::BoneState b;
			b.name = p->pszName();
			b.local.pos = sfm::Vec3( p->pos.x, p->pos.y, p->pos.z );
			b.local.rot = sfm::Quat( p->quat.x, p->quat.y, p->quat.z, p->quat.w );
			b.parent = p->parent;
			bones.push_back( b );
		}

		// Stand like the model's first animation does; the bind pose is usually a T
		CStudioHdr hdr( pStudio, mdlcache );
		if ( hdr.SequencesAvailable() && hdr.GetNumSeq() > 0 )
		{
			int nSequence = 0;
			static const char *names[] = { "stand_melee", "ref", "idle", "stand_primary" };
			for ( int n = 0; n < ARRAYSIZE( names ); ++n )
			{
				int nFound = -1;
				for ( int i = 0; i < hdr.GetNumSeq() && nFound < 0; ++i )
				{
					if ( !V_stricmp( hdr.pSeqdesc( i ).pszLabel(), names[n] ) )
						nFound = i;
				}
				if ( nFound >= 0 )
				{
					nSequence = nFound;
					break;
				}
			}
			std::vector<Transform> pose;
			SequencePose( hdr, nSequence, 0.0f, pose );
			for ( size_t i = 0; i < bones.size() && i < pose.size(); ++i )
				bones[i].local = pose[i];
		}
		for ( int i = 0; i < hdr.numflexcontrollers(); ++i )
		{
			mstudioflexcontroller_t *p = hdr.pFlexcontroller( (LocalFlexController_t)i );
			sfm::FlexInfo f;
			f.name = p->pszName();
			f.group = p->pszType();
			f.restValue = p->max != p->min ? clamp( -p->min / ( p->max - p->min ), 0.0f, 1.0f ) : 0.0f;
			flexes.push_back( f );
		}
	}
	if ( bones.empty() )
	{
		SetStatus( "Can't load %s", szModel );
		return false;
	}

	m_Session.BeginUndo( "Add model" );
	DmxElement *e = m_Session.AddModel( nShot, szModel, bones, flexes );
	if ( e )
		m_Session.KeyTransform( nShot, e->Elem( "transform" ), m_nTime, FromView( origin, angles ) );
	m_Session.EndUndo();
	if ( !e )
		return false;
	Changed();
	SyncScene();
	SFMEd()->SelectByTarget( e, "rootTransform" );
	SetStatus( "Added %s: %d bones, %d face sliders", szModel, (int)bones.size(), (int)flexes.size() );
	return true;
}

C_SFMPuppet *CSFMClientImpl::FindPuppet( const DmxElement *pModel, const sfm::ModelState **ppState )
{
	for ( size_t i = 0; i < m_Session.Models().size(); ++i )
	{
		if ( m_Session.Models()[i].element != pModel )
			continue;
		*ppState = &m_Session.Models()[i];
		FOR_EACH_VEC( m_Puppets, k )
		{
			if ( m_Puppets[k].element == pModel )
				return m_Puppets[k].entity.Get();
		}
	}
	return NULL;
}

bool CSFMClientImpl::ControlWorld( const sfm::Control &c, Transform &parent, Transform &world )
{
	if ( !c.isTransform )
		return false;
	const DmxElement *pChannel = c.element->Elem( "positionChannel" );
	if ( !pChannel )
		pChannel = c.element->Elem( "orientationChannel" );
	const DmxElement *pTransform = pChannel ? pChannel->Elem( "toElement" ) : NULL;
	const sfm::AnimSet *pSet = NULL;
	const std::vector<sfm::AnimSet> &sets = SFMEd()->AnimSets();
	for ( size_t i = 0; i < sets.size() && !pSet; ++i )
	{
		const std::vector<DmxElement *> &controls = sets[i].element->Elems( "controls" );
		if ( std::find( controls.begin(), controls.end(), c.element ) != controls.end() )
			pSet = &sets[i];
	}
	if ( !pTransform || !pSet || !pSet->target )
		return false;

	return m_Session.WorldTransform( pTransform, world ) && m_Session.ParentTransform( pTransform, parent );
}

bool CSFMClientImpl::ModelBones( const DmxElement *pModel, std::vector<Bone_t> &bones )
{
	const sfm::ModelState *pState = NULL;
	C_SFMPuppet *pPuppet = FindPuppet( pModel, &pState );
	CStudioHdr *pHdr = pPuppet ? pPuppet->GetModelPtr() : NULL;
	bones.clear();
	if ( !pHdr || !pState->visible )
		return false;
	for ( int i = 0; i < pHdr->numbones(); ++i )
	{
		Transform parent, world;
		if ( !pPuppet->BoneWorld( *pState, i, parent, world ) )
			return false;
		Bone_t b;
		b.parent = pHdr->boneParent( i );
		b.pos = ToVector( world.pos );
		b.name = pHdr->pBone( i )->pszName();
		bones.push_back( b );
	}
	return true;
}

bool CSFMClientImpl::ModelBounds( const DmxElement *pModel, Vector &mins, Vector &maxs )
{
	const sfm::ModelState *pState = NULL;
	C_SFMPuppet *pPuppet = FindPuppet( pModel, &pState );
	if ( !pPuppet || !pState->visible || !pPuppet->GetModel() )
		return false;
	pPuppet->GetRenderBoundsWorldspace( mins, maxs );
	return true;
}

//-----------------------------------------------------------------------------
// Animation and materials from outside, and scripts
//-----------------------------------------------------------------------------
bool CSFMClientImpl::ModelSequences( const DmxElement *pModel, std::vector<std::string> &names )
{
	names.clear();
	CSFMStudioModel model( pModel->Str( "modelName" ).c_str() );
	if ( !model.Get() )
		return false;
	CStudioHdr hdr( model.Get(), mdlcache );
	for ( int i = 0; hdr.SequencesAvailable() && i < hdr.GetNumSeq(); ++i )
	{
		// Differences to another animation make no sense on their own
		const mstudioseqdesc_t &seq = hdr.pSeqdesc( i );
		names.push_back( seq.flags & STUDIO_DELTA ? "" : seq.pszLabel() );
	}
	return true;
}

bool CSFMClientImpl::Import( DmxElement *pModel, const sfm::AnimClip &clip, const char *pszWhat )
{
	int nShot = m_Session.ShotAt( m_nTime );
	int nBones = nShot >= 0 ? m_Session.ImportAnimation( nShot, pModel, m_nTime, clip ) : 0;
	if ( !nBones )
	{
		SetStatus( "%s: none of its bones are in this model", pszWhat );
		return false;
	}
	Changed();
	const sfm::Shot &s = m_Session.Shots()[ nShot ];
	bool bCut = m_nTime + clip.Duration() > s.start + s.duration;
	SetStatus( "Imported %s: %.2f seconds on %d of %d bones%s", pszWhat, sfm::TimeToSeconds( clip.Duration() ), nBones,
		(int)pModel->Elems( "bones" ).size(), bCut ? ", cut off at the end of the shot" : "" );
	return true;
}

bool CSFMClientImpl::ImportSequence( DmxElement *pModel, int nSequence )
{
	CSFMStudioModel model( pModel->Str( "modelName" ).c_str() );
	if ( !model.Get() )
		return false;
	CStudioHdr hdr( model.Get(), mdlcache );
	if ( nSequence < 0 || nSequence >= hdr.GetNumSeq() )
		return false;
	float poseparam[ MAXSTUDIOPOSEPARAM ];
	for ( int i = 0; i < MAXSTUDIOPOSEPARAM; ++i )
		poseparam[i] = 0.5f;
	float flLength = Studio_Duration( &hdr, nSequence, poseparam );
	int nFrames = clamp( (int)ceilf( flLength * SFMEd()->fps ), 0, 100000 );

	sfm::AnimClip clip;
	for ( int i = 0; i < hdr.numbones(); ++i )
		clip.bones.push_back( hdr.pBone( i )->pszName() );
	for ( int i = 0; i <= nFrames; ++i )
	{
		float flCycle = nFrames ? (float)i / nFrames : 0.0f;
		clip.times.push_back( sfm::SecondsToTime( flCycle * flLength ) );
		clip.poses.push_back( std::vector<Transform>() );
		SequencePose( hdr, nSequence, MIN( flCycle, 0.99999f ), clip.poses.back() );
	}
	return Import( pModel, clip, hdr.pSeqdesc( nSequence ).pszLabel() );
}

bool CSFMClientImpl::ImportAnimation( DmxElement *pModel, const char *pszPath )
{
	CUtlBuffer buf;
	if ( !g_pFullFileSystem->ReadFile( pszPath, NULL, buf ) )
	{
		SetStatus( "Can't read %s", pszPath );
		return false;
	}
	sfm::AnimClip clip;
	std::string error;
	const char *pszExt = V_GetFileExtension( pszPath );
	bool bOk = pszExt && !V_stricmp( pszExt, "smd" ) ? clip.LoadSmd( (const char *)buf.Base(), buf.TellPut(), 30.0f, error )
		: clip.LoadDmx( buf.Base(), buf.TellPut(), error );
	if ( !bOk )
	{
		SetStatus( "%s: %s", V_UnqualifiedFileName( pszPath ), error.c_str() );
		return false;
	}
	return Import( pModel, clip, V_UnqualifiedFileName( pszPath ) );
}

bool CSFMClientImpl::AddOverrideMaterials( DmxElement *pModel )
{
	CSFMStudioModel model( pModel->Str( "modelName" ).c_str() );
	int nShot = m_Session.ShotAt( m_nTime );
	std::vector<std::string> names;
	for ( int i = 0; model.Get() && i < model.Get()->numtextures; ++i )
		names.push_back( ModelMaterial( model.Get(), i ) );
	if ( nShot < 0 || !m_Session.AddOverrideMaterials( nShot, pModel, names ) )
	{
		SetStatus( "%s has override materials already", pModel->name.c_str() );
		return false;
	}
	Changed();
	SetStatus( "Added %d override materials to %s. Right-click one in the element viewer to add values such as $color2", (int)names.size(), pModel->name.c_str() );
	return true;
}

// Where the original Source Filmmaker is, "" if it isn't installed
static std::string FindSFM()
{
	std::vector<std::string> candidates;
	char sz[MAX_PATH] = "";
	if ( steamapicontext && steamapicontext->SteamApps() && steamapicontext->SteamApps()->GetAppInstallDir( 1840, sz, sizeof( sz ) ) )
		candidates.push_back( sz );

	// Next to TF2 or anything else that comes out of a Steam library
	std::vector<char> paths( 64 * 1024 );
	g_pFullFileSystem->GetSearchPath( "GAME", false, paths.data(), (int)paths.size() );
	CUtlStringList list;
	V_SplitString( paths.data(), ";", list );
	FOR_EACH_VEC( list, i )
	{
		V_strcpy_safe( sz, list[i] );
		V_FixSlashes( sz, '/' );
		const char *pszCommon = V_stristr( sz, "/steamapps/common/" );
		if ( pszCommon )
			candidates.push_back( std::string( sz, pszCommon - sz ) + "/steamapps/common/SourceFilmmaker" );
	}
	for ( size_t i = 0; i < candidates.size(); ++i )
	{
		V_strcpy_safe( sz, candidates[i].c_str() );
		V_FixSlashes( sz, '/' );
		V_StripTrailingSlash( sz );
		if ( g_pFullFileSystem->IsDirectory( ( std::string( sz ) + "/game/usermod" ).c_str() ) )
			return sz;
	}
	return "";
}

bool CSFMClientImpl::Init()
{
	m_Session.SetModelInfoSource( GetModelInfo );
	static const char *folder = "scripts/sfm/animset";
	g_pFullFileSystem->AddSearchPath( ( std::string( engine->GetGameDirectory() ) + "/" + folder ).c_str(), "SFMSCRIPTS", PATH_ADD_TO_TAIL );
	g_pFullFileSystem->AddSearchPath( ( std::string( engine->GetGameDirectory() ) + "/" + CONVERTED ).c_str(), "GAME", PATH_ADD_TO_HEAD );
	std::string sfm = sfm_mountsfm.GetBool() ? FindSFM() : "";
	if ( !sfm.empty() )
	{
		// Behind everything else, so nothing of TF2 is replaced
		static const char *mods[] = { "usermod", "workshop", "platform" };
		for ( int i = 0; i < ARRAYSIZE( mods ); ++i )
		{
			std::string dir = sfm + "/game/" + mods[i];
			if ( i < 2 )
				g_pFullFileSystem->AddSearchPath( dir.c_str(), "GAME", PATH_ADD_TO_TAIL );
			g_pFullFileSystem->AddSearchPath( ( dir + "/" + folder ).c_str(), "SFMSCRIPTS", PATH_ADD_TO_TAIL );
		}
		Msg( "SFM: using the content of %s\n", sfm.c_str() );
	}
	return true;
}

const std::vector<std::string> &CSFMClientImpl::Scripts()
{
	m_Scripts.clear();
	FileFindHandle_t h;
	for ( const char *p = g_pFullFileSystem->FindFirstEx( "*.py", "SFMSCRIPTS", &h ); p; p = g_pFullFileSystem->FindNext( h ) )
	{
		if ( std::find( m_Scripts.begin(), m_Scripts.end(), p ) == m_Scripts.end() )
			m_Scripts.push_back( p );
	}
	g_pFullFileSystem->FindClose( h );
	struct Less { static bool Compare( const std::string &a, const std::string &b ) { return V_stricmp( a.c_str(), b.c_str() ) < 0; } };
	std::sort( m_Scripts.begin(), m_Scripts.end(), Less::Compare );
	return m_Scripts;
}

static std::string s_ScriptOutput;
static void PrintScript( void *, const char *psz, size_t n ) { s_ScriptOutput.append( psz, n ); }

bool CSFMClientImpl::RunScript( const char *pszName )
{
	int nShot = m_bOpen ? m_Session.ShotAt( m_nTime ) : -1;
	const sfm::AnimSet *pSet = SFMEd()->SelectedSet();
	if ( nShot < 0 || !pSet )
	{
		SetStatus( "Select what the script should work on first" );
		return false;
	}
	CUtlBuffer buf;
	if ( !g_pFullFileSystem->ReadFile( pszName, "SFMSCRIPTS", buf ) )
	{
		SetStatus( "Can't read %s", pszName );
		return false;
	}

	// The objects behind the selected controls, in SFM's order
	std::vector<DmxElement *> selected, dags = m_Session.AnimSetDags( nShot, pSet->element );
	const std::vector<sfm::Control> controls = SFMEd()->Controls();
	for ( size_t i = 0; i < controls.size() && controls.size() < 20; ++i )
	{
		for ( size_t d = 0; d < dags.size(); ++d )
		{
			if ( m_Session.TransformControlOf( pSet->element, dags[d] ) == controls[i].element )
				selected.push_back( dags[d] );
		}
	}
	DmxElement *pElement = pSet->element;
	s_ScriptOutput.clear();
	m_Session.SetBakeRate( SFMEd()->fps );
	bool bOk = m_Session.RunScript( nShot, m_nTime, pElement, selected, pszName, std::string( (const char *)buf.Base(), buf.TellPut() ), PrintScript, NULL );

	// In pieces: the console cuts long texts off
	for ( size_t i = 0; i < s_ScriptOutput.size(); i += 1000 )
	{
		if ( bOk )
			Msg( "%s", s_ScriptOutput.substr( i, 1000 ).c_str() );
		else
			Warning( "%s", s_ScriptOutput.substr( i, 1000 ).c_str() );
	}
	Changed();
	if ( bOk )
		SetStatus( "%s is done", pszName );
	else
	{
		// The last line says what went wrong
		std::string line = s_ScriptOutput;
		while ( !line.empty() && line[ line.size() - 1 ] == '\n' )
			line.resize( line.size() - 1 );
		size_t n = line.rfind( '\n' );
		SetStatus( "%s stopped, nothing was changed: %s", pszName, n == std::string::npos ? line.c_str() : line.c_str() + n + 1 );
	}
	return bOk;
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

bool CSFMClientImpl::GotoMap( const char *pszMap )
{
	char szWanted[MAX_PATH], szCurrent[MAX_PATH] = "";
	V_FileBase( pszMap, szWanted, sizeof( szWanted ) );
	if ( HasWorld() )
		V_FileBase( engine->GetLevelName(), szCurrent, sizeof( szCurrent ) );
	if ( !szWanted[0] || !V_stricmp( szWanted, szCurrent ) )
		return szWanted[0] != '\0';

	// The name may come out of a file and ends up in a console command, so only let map names through
	for ( const char *p = szWanted; *p; ++p )
	{
		if ( !V_isalnum( *p ) && *p != '_' && *p != '-' && *p != '.' )
		{
			SetStatus( "The session has an invalid map name" );
			return false;
		}
	}
	char szPath[MAX_PATH];
	V_sprintf_safe( szPath, "maps/%s.bsp", szWanted );
	if ( !g_pFullFileSystem->FileExists( szPath, "GAME" ) )
	{
		SetStatus( "The map %s isn't installed", szWanted );
		return false;
	}
	char szCommand[MAX_PATH + 32];
	V_sprintf_safe( szCommand, "maxplayers 1; map %s\n", szWanted );
	engine->ClientCmd_Unrestricted( szCommand );
	return true;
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
	if ( !HasWorld() )
		return;
	if ( m_bPlaceCameras )
		PlaceCameras();
	if ( !m_bOpen )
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
		m_bDirty = false;
		SyncScene();
		if ( !m_bReported )
			ReportUnsupported();
	}
}

void CSFMClientImpl::ReportUnsupported()
{
	m_bReported = true;
	std::map<std::string, int>::const_iterator it;
	for ( it = m_Session.Unsupported().begin(); it != m_Session.Unsupported().end(); ++it )
		Warning( "SFM: this version can't play %s yet\n", it->first.c_str() );
}

int CSFMClientImpl::GetViews( SFMView_t *pViews )
{
	CSFMEditor *pEditor = SFMEd();
	if ( m_Render.active )
	{
		// The film camera and nothing else, at the size of the finished picture
		SFMViewport_t old = pEditor->viewports[0];
		pEditor->viewports[0].mode = CAMERA_SHOT;
		pEditor->GetViewportCamera( 0, pViews[0] );
		pEditor->viewports[0] = old;
		pViews[0].x = pViews[0].y = 0;
		pViews[0].w = m_Render.width;
		pViews[0].h = m_Render.height;
		int sw, sh;
		engine->GetScreenSize( sw, sh );
		if ( sw < m_Render.width || sh < m_Render.height )
			return 0;		// the window hasn't grown yet

		// Depth of field: every sample looks from another point of the lens at the same picture in focus
		float flAperture = m_Session.Camera().valid ? m_Session.Camera().aperture : 0.0f;
		float flFocus = MAX( m_Session.Camera().focalDistance, 1.0f );
		if ( m_Render.samples > 1 && flAperture > 0.0f && m_Render.warmup == 0 )
		{
			float r = flAperture * sqrtf( fmodf( ( m_Render.sample + 0.5f ) * 0.6180339887f, 1.0f ) ), a = m_Render.sample * 2.3999632f;
			float dx = r * cosf( a ), dy = r * sinf( a );
			Vector right, up;
			AngleVectors( pViews[0].angles, NULL, &right, &up );
			pViews[0].origin += right * dx + up * dy;
			float w = 2.0f * flFocus * tanf( DEG2RAD( pViews[0].fov ) * 0.5f );
			pViews[0].shiftX = -dx / w;
			pViews[0].shiftY = -dy / ( w * m_Render.height / m_Render.width );
		}
		return 1;
	}
	int n = 0;
	for ( int i = 0; i < SFM_MAX_VIEWS; ++i )
	{
		const SFMViewport_t &v = pEditor->viewports[i];
		if ( v.visible && v.w > 7 && v.h > 7 && pEditor->GetViewportCamera( i, pViews[n] ) )
			++n;
	}
	return n;
}

//-----------------------------------------------------------------------------
// Rendering to images. One engine frame per sample; a finished frame is the average
// of all its samples in linear light, which gives motion blur.
//-----------------------------------------------------------------------------
bool CSFMClientImpl::StartRender( const char *pszFolder, int nWidth, int nHeight, float flFps, int nSamples, float flShutter )
{
	if ( !m_bOpen || !HasWorld() || m_Render.active )
	{
		SetStatus( "Open a session and wait for its map before rendering" );
		return false;
	}
	int sw, sh;
	engine->GetScreenSize( sw, sh );
	if ( nWidth < 16 || nHeight < 16 || nWidth > 16384 || nHeight > 16384 )
	{
		SetStatus( "Pictures can have 16 to 16384 pixels each way" );
		return false;
	}
	Play( false );
	m_Render.windowWidth = m_Render.windowHeight = 0;
	if ( nWidth > sw || nHeight > sh )
	{
		// What is drawn into has the size of the window, so that has to grow for a while
		m_Render.windowWidth = sw;
		m_Render.windowHeight = sh;
		char szCommand[64];
		V_sprintf_safe( szCommand, "mat_setvideomode %d %d 1\n", MAX( nWidth, sw ), MAX( nHeight, sh ) );
		engine->ClientCmd_Unrestricted( szCommand );
	}
	m_Render.fps = clamp( flFps, 1.0f, 1000.0f );
	m_Render.samples = clamp( nSamples, 1, 1024 );
	m_Render.shutter = clamp( flShutter, 0.0f, 1.0f );
	m_Render.frame = m_Render.sample = 0;
	m_Render.frames = MAX( 1, (int)( sfm::TimeToSeconds( m_Session.Duration() ) * m_Render.fps + 0.001 ) );
	m_Render.width = nWidth;
	m_Render.height = nHeight;
	m_Render.warmup = 40;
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
	framerate.SetValue( 10.0f );		// 40 frames, 4 seconds for the exposure to settle on the first picture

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
	if ( m_Render.windowWidth )
	{
		char szCommand[64];
		V_sprintf_safe( szCommand, "mat_setvideomode %d %d 1\n", m_Render.windowWidth, m_Render.windowHeight );
		engine->ClientCmd_Unrestricted( szCommand );
	}
	m_Accum.Purge();
	m_Pixels.Purge();
	SetTime( m_Render.resumeTime );
	if ( m_Render.frame < m_Render.frames )
		SetStatus( "Export stopped after %d of %d pictures", m_Render.frame, m_Render.frames );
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
		if ( --m_Render.warmup == 0 )
		{
			ConVarRef framerate( "host_framerate" );
			framerate.SetValue( m_Render.fps * m_Render.samples );
		}
		return;
	}
	m_Render.waiting = false;

	if ( !m_Pixels.Count() )
	{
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
int  SFM_GetViews( SFMView_t *pViews )						{ return s_SFM.GetViews( pViews ); }
void SFM_OnViewRendered( const CViewSetup &view )			{ s_SFM.OnViewRendered( view ); }

static float s_flBloomScale = 0.28f;
float SFM_BloomScale() { return s_flBloomScale; }

void SFM_ApplyView( const SFMView_t &from, CViewSetup &to, int nView )
{
	s_flBloomScale = from.bloom;
	to.x = to.m_nUnscaledX = from.x;
	to.y = to.m_nUnscaledY = from.y;
	to.width = to.m_nUnscaledWidth = from.w;
	to.height = to.m_nUnscaledHeight = from.h;
	to.origin = from.origin;
	to.angles = from.angles;
	to.fov = to.fovViewmodel = from.fov;
	to.m_flAspectRatio = (float)from.w / from.h;
	if ( from.shiftX != 0.0f || from.shiftY != 0.0f )
	{
		to.m_bOffCenter = true;
		to.m_flOffCenterLeft = from.shiftX;
		to.m_flOffCenterRight = 1.0f + from.shiftX;
		to.m_flOffCenterBottom = from.shiftY;
		to.m_flOffCenterTop = 1.0f + from.shiftY;
	}
}

int SFM_ShadowDepthTextureCount( int nDefault )
{
	// One texture per light that casts shadows. The original SFM stopped at 8.
	return clamp( CommandLine()->ParmValue( "-sfm_maxshadowedlights", 32 ), 1, 512 );
}

//-----------------------------------------------------------------------------
// Console commands. The workspace does all of this too; these are for scripts.
//-----------------------------------------------------------------------------
CON_COMMAND( sfm_new, "sfm_new <map> [seconds]: start a new session" )
{
	if ( args.ArgC() < 2 )
		Msg( "Usage: sfm_new <map> [seconds]\n" );
	else
		SFM()->New( args[1], args.ArgC() > 2 ? V_atof( args[2] ) : 60.0f );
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

CON_COMMAND( sfm_play, "Play or pause" )
{
	SFM()->Play( !SFM()->IsPlaying() );
}

CON_COMMAND( sfm_seek, "sfm_seek <seconds>" )
{
	if ( args.ArgC() > 1 )
		SFM()->SetTime( sfm::SecondsToTime( V_atof( args[1] ) ) );
}

CON_COMMAND( sfm_addmodel, "sfm_addmodel <models/x.mdl>: put a model in front of the first viewport" )
{
	SFMView_t view;
	if ( args.ArgC() < 2 )
		Msg( "Usage: sfm_addmodel <models/x.mdl>\n" );
	else if ( SFMEd()->GetViewportCamera( 0, view ) )
	{
		Vector origin;
		SFM_PlaceInView( view, origin );
		SFM()->AddModel( args[1], origin, QAngle( 0, view.angles.y + 180.0f, 0 ) );
	}
}

CON_COMMAND( sfm_render, "sfm_render <name> [width] [height] [fps] [samples] [shutter 0-1]: write the film as images to renders/<name>" )
{
	if ( args.ArgC() < 2 )
	{
		Msg( "Usage: sfm_render <name> [width] [height] [fps] [samples] [shutter 0-1]\n" );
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
	SFM()->StartRender( args[1], args.ArgC() > 2 ? V_atoi( args[2] ) : 1280, args.ArgC() > 3 ? V_atoi( args[3] ) : 720,
		args.ArgC() > 4 ? V_atof( args[4] ) : 24.0f, args.ArgC() > 5 ? V_atoi( args[5] ) : 1, args.ArgC() > 6 ? V_atof( args[6] ) : 0.5f );
}

CON_COMMAND( sfm_stoprender, "Stop rendering" )
{
	SFM()->StopRender();
}
