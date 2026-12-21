//========= Custom Source Filmmaker ============//
//
// Purpose: What is selected, which mode is active, and how edits are applied.
//
//==============================================//
#include "cbase.h"
#include "sfm_client.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

using namespace sfm;

static CSFMEditor s_Editor;
CSFMEditor *SFMEd() { return &s_Editor; }

QAngle ToAngles( const Quat &q )
{
	// The engine's angles are pitch, yaw, roll
	Vec3 e = QuatToEuler( q );
	return QAngle( e.y, e.z, e.x );
}

Transform FromView( const Vector &origin, const QAngle &angles )
{
	Transform t;
	t.pos = Vec3( origin.x, origin.y, origin.z );
	t.rot = EulerToQuat( Vec3( angles.z, angles.x, angles.y ) );
	return t;
}

CSFMEditor::CSFMEditor() : mode( MODE_CLIP ), tool( TOOL_SELECT ), snapFrames( true ), showBones( false ), fps( 24.0f ),
	hasSelection( false ), balance( 0.0f ), m_nSetsRevision( -1 ), m_nSetsShot( -1 ), m_nControlsRevision( -1 ), m_nSelection( 0 )
{
	selection.falloffIn = selection.holdIn = selection.holdOut = selection.falloffOut = 0;
	for ( int i = 0; i < SFM_MAX_VIEWS; ++i )
	{
		SFMViewport_t &v = viewports[i];
		v.mode = i == 0 ? CAMERA_WORK : CAMERA_SHOT;
		v.workOrigin.Init();
		v.workAngles.Init();
		v.workFov = 75.0f;
		v.visible = false;
		v.x = v.y = v.w = v.h = 0;
	}
}

void CSFMEditor::Reset()
{
	SelectNothing();
	hasSelection = false;
	m_nSetsRevision = m_nControlsRevision = -1;
}

int CSFMEditor::Shot() const
{
	return SFM()->IsOpen() ? SFM()->GetSession().ShotAt( SFM()->GetTime() ) : -1;
}

const std::vector<AnimSet> &CSFMEditor::AnimSets()
{
	int nShot = Shot(), nRevision = SFM()->GetSession().Revision();
	if ( nShot != m_nSetsShot || nRevision != m_nSetsRevision )
	{
		m_nSetsShot = nShot;
		m_nSetsRevision = nRevision;
		if ( nShot >= 0 )
			m_Sets = SFM()->GetSession().AnimSets( nShot );
		else
			m_Sets.clear();
		m_nControlsRevision = -1;
	}
	return m_Sets;
}

const AnimSet *CSFMEditor::SelectedSet()
{
	// By name, so that the selection carries over to the next shot, where the same actor is another element
	const std::vector<AnimSet> &sets = AnimSets();
	for ( size_t i = 0; i < sets.size(); ++i )
	{
		if ( sets[i].name == m_SelectedSet )
			return &sets[i];
	}
	return NULL;
}

void CSFMEditor::Collect( const ControlGroup &g, std::vector<Control> &out )
{
	out.insert( out.end(), g.controls.begin(), g.controls.end() );
	for ( size_t i = 0; i < g.children.size(); ++i )
		Collect( g.children[i], out );
}

const std::vector<Control> &CSFMEditor::Controls()
{
	const AnimSet *pSet = SelectedSet();
	if ( m_nControlsRevision != m_nSetsRevision )
	{
		m_nControlsRevision = m_nSetsRevision;
		m_Controls.clear();
		if ( pSet )
		{
			std::vector<Control> all;
			Collect( pSet->root, all );
			for ( size_t i = 0; i < all.size(); ++i )
			{
				if ( std::find( m_SelectedControls.begin(), m_SelectedControls.end(), all[i].name ) != m_SelectedControls.end() )
					m_Controls.push_back( all[i] );
			}
		}
	}
	return m_Controls;
}

const Control *CSFMEditor::Focus()
{
	const std::vector<Control> &controls = Controls();
	for ( size_t i = 0; i < controls.size(); ++i )
	{
		if ( controls[i].isTransform )
			return &controls[i];
	}
	return NULL;
}

void CSFMEditor::SelectNothing()
{
	m_SelectedSet.clear();
	m_SelectedControls.clear();
	m_nControlsRevision = -1;
	++m_nSelection;
}

void CSFMEditor::SelectSet( DmxElement *pSet )
{
	SelectNothing();
	const std::vector<AnimSet> &sets = AnimSets();
	for ( size_t i = 0; i < sets.size(); ++i )
	{
		if ( sets[i].element == pSet )
			SelectGroup( pSet, sets[i].root );
	}
}

void CSFMEditor::SelectGroup( DmxElement *pSet, const ControlGroup &group )
{
	SelectNothing();
	m_SelectedSet = pSet->name;
	std::vector<Control> all;
	Collect( group, all );
	for ( size_t i = 0; i < all.size(); ++i )
		m_SelectedControls.push_back( all[i].name );
}

void CSFMEditor::SelectControl( DmxElement *pSet, const Control &c )
{
	SelectNothing();
	m_SelectedSet = pSet->name;
	m_SelectedControls.push_back( c.name );
}

bool CSFMEditor::SelectByTarget( const DmxElement *pTarget, const char *pszControl )
{
	const std::vector<AnimSet> &sets = AnimSets();
	for ( size_t i = 0; i < sets.size(); ++i )
	{
		if ( sets[i].target != pTarget )
			continue;
		std::vector<Control> all;
		Collect( sets[i].root, all );
		for ( size_t k = 0; k < all.size(); ++k )
		{
			if ( pszControl ? !V_stricmp( all[k].name.c_str(), pszControl ) : all[k].isTransform )
			{
				SelectControl( sets[i].element, all[k] );
				return true;
			}
		}
		SelectSet( sets[i].element );
		return true;
	}
	return false;
}

int CSFMEditor::Snap( int nTime ) const
{
	if ( !snapFrames )
		return nTime;
	double flFrame = floor( TimeToSeconds( nTime ) * fps + 0.5 );
	return SecondsToTime( flFrame / fps );
}

TimeSelection CSFMEditor::EffectiveSelection() const
{
	if ( mode == MODE_MOTION && hasSelection )
		return selection;
	TimeSelection all = { 0, 0, 0, 0 };
	int nShot = Shot();
	if ( nShot >= 0 )
	{
		const sfm::Shot &s = SFM()->GetSession().Shots()[ nShot ];
		all.falloffIn = all.holdIn = s.start;
		all.holdOut = all.falloffOut = s.start + s.duration;
	}
	return all;
}

bool CSFMEditor::SetSlider( const Control &c, const float *pLeftRight )
{
	int nShot = Shot();
	if ( nShot < 0 )
		return false;
	Session &s = SFM()->GetSession();
	bool bOk = mode == MODE_GRAPH ? s.KeyControl( nShot, c, SFM()->GetTime(), pLeftRight )
		: s.SetControl( nShot, c, EffectiveSelection(), pLeftRight, SFM()->GetTime() );
	SFM()->Changed();
	return bOk;
}

bool CSFMEditor::SetTransform( const Control &c, const Transform &local )
{
	int nShot = Shot();
	if ( nShot < 0 )
		return false;
	Session &s = SFM()->GetSession();
	bool bOk = mode == MODE_GRAPH ? s.KeyControl( nShot, c, SFM()->GetTime(), local )
		: s.SetControl( nShot, c, EffectiveSelection(), local, SFM()->GetTime() );
	SFM()->Changed();
	return bOk;
}

void CSFMEditor::ApplyPreset( int nPreset, float flAmount )
{
	int nShot = Shot();
	if ( nShot < 0 )
		return;
	Session &s = SFM()->GetSession();
	std::vector<Control> controls = Controls();
	for ( size_t i = 0; i < controls.size(); ++i )
		s.ApplyPreset( nShot, controls[i], EffectiveSelection(), nPreset, SFM()->GetTime(), flAmount );
	SFM()->Changed();
}

//-----------------------------------------------------------------------------
// Viewports
//-----------------------------------------------------------------------------
DmxElement *CSFMEditor::ViewportCamera( int nViewport )
{
	const SFMViewport_t &v = viewports[ nViewport ];
	int nShot = Shot();
	if ( v.mode == CAMERA_WORK || nShot < 0 )
		return NULL;
	Session &s = SFM()->GetSession();
	if ( v.mode == CAMERA_OTHER )
	{
		std::vector<DmxElement *> cameras = s.Cameras( nShot );
		for ( size_t i = 0; i < cameras.size(); ++i )
		{
			if ( cameras[i]->name == v.camera )
				return cameras[i];
		}
	}
	return s.Shots()[ nShot ].clip->Elem( "camera" );
}

bool CSFMEditor::GetViewportCamera( int nViewport, SFMView_t &view )
{
	const SFMViewport_t &v = viewports[ nViewport ];
	view.x = v.x;
	view.y = v.y;
	view.w = v.w;
	view.h = v.h;
	DmxElement *pCamera = ViewportCamera( nViewport );
	Transform world;
	if ( pCamera && SFM()->GetSession().WorldTransform( pCamera, world ) )
	{
		view.origin = ToVector( world.pos );
		view.angles = ToAngles( world.rot );
		view.fov = clamp( pCamera->Float( "fieldOfView", 60.0f ), 1.0f, 170.0f );
		return true;
	}
	view.origin = v.workOrigin;
	view.angles = v.workAngles;
	view.fov = v.workFov;
	return true;
}

void CSFMEditor::MoveViewportCamera( int nViewport, const Vector &origin, const QAngle &angles )
{
	DmxElement *pCamera = ViewportCamera( nViewport );
	if ( !pCamera )
	{
		viewports[ nViewport ].workOrigin = origin;
		viewports[ nViewport ].workAngles = angles;
		return;
	}

	const std::vector<AnimSet> &sets = AnimSets();
	for ( size_t i = 0; i < sets.size(); ++i )
	{
		if ( sets[i].target != pCamera )
			continue;
		std::vector<Control> all;
		Collect( sets[i].root, all );
		for ( size_t k = 0; k < all.size(); ++k )
		{
			Transform parent, world;
			if ( all[k].isTransform && SFM()->ControlWorld( all[k], parent, world ) )
			{
				Control c = all[k];		// SetTransform invalidates the list
				SetTransform( c, Concat( Inverse( parent ), FromView( origin, angles ) ) );
				return;
			}
		}
	}
}

//-----------------------------------------------------------------------------
// Projection
//-----------------------------------------------------------------------------
SFMProjection_t::SFMProjection_t( const SFMView_t &v ) : view( v )
{
	AngleVectors( v.angles, &forward, &right, &up );
	tanX = tanf( DEG2RAD( v.fov ) * 0.5f );
	tanY = tanX * v.h / MAX( v.w, 1 );
}

bool SFMProjection_t::ToScreen( const Vector &world, float &x, float &y ) const
{
	Vector d = world - view.origin;
	float z = DotProduct( d, forward );
	if ( z < 1.0f )
		return false;
	x = view.x + view.w * 0.5f * ( 1.0f + DotProduct( d, right ) / ( z * tanX ) );
	y = view.y + view.h * 0.5f * ( 1.0f - DotProduct( d, up ) / ( z * tanY ) );
	return true;
}

void SFMProjection_t::ToRay( float x, float y, Vector &start, Vector &dir ) const
{
	float fx = ( ( x - view.x ) / ( view.w * 0.5f ) - 1.0f ) * tanX;
	float fy = ( 1.0f - ( y - view.y ) / ( view.h * 0.5f ) ) * tanY;
	start = view.origin;
	dir = forward + right * fx + up * fy;
	VectorNormalize( dir );
}

float SFMProjection_t::PixelsPerUnit( const Vector &at ) const
{
	float z = MAX( DotProduct( at - view.origin, forward ), 1.0f );
	return view.w * 0.5f / ( z * tanX );
}
