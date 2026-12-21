//========= Custom Source Filmmaker ============//
//
// Purpose: A viewport: the picture, flying the camera, picking things and moving
//          them with manipulators, and the transport underneath.
//
//==============================================//
#include "cbase.h"
#include "engine/IEngineTrace.h"
#include "collisionutils.h"
#include "sfm_ui.h"
#include <set>

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

using namespace vgui;

static ConVar sfm_flyspeed( "sfm_flyspeed", "300", FCVAR_ARCHIVE, "How fast W A S D moves the camera, in units per second" );

void SFM_PlaceInView( const SFMView_t &view, Vector &origin )
{
	Vector forward;
	AngleVectors( view.angles, &forward );
	trace_t tr;
	Ray_t ray;
	CTraceFilterWorldOnly filter;
	ray.Init( view.origin, view.origin + forward * 200.0f );
	enginetrace->TraceRay( ray, MASK_SOLID, &filter, &tr );
	Vector at = tr.endpos - forward * 16.0f;
	ray.Init( at, at - Vector( 0, 0, 400 ) );
	enginetrace->TraceRay( ray, MASK_SOLID, &filter, &tr );
	origin = tr.fraction < 1.0f && !tr.startsolid ? tr.endpos : at;
}

class CSFMViewport : public CSFMPage
{
	DECLARE_CLASS_SIMPLE( CSFMViewport, CSFMPage );
public:
	enum { HEADER = 38, TOOLBAR = 38, AXIS_PIXELS = 78 };
	enum Drag_t { DRAG_NONE, DRAG_PENDING, DRAG_LOOK, DRAG_PAN, DRAG_MOVE, DRAG_ROTATE, DRAG_SCREEN };

	explicit CSFMViewport( int n );
	virtual void ApplySchemeSettings( IScheme *pScheme )
	{
		BaseClass::ApplySchemeSettings( pScheme );
		m_hTimecode = pScheme->GetFont( "Timecode", false );
		SetPaintBackgroundEnabled( false );
	}
	virtual void PerformLayout();
	virtual void OnThink();
	virtual void OnPageHidden() { SFMEd()->viewports[ m_n ].visible = false; }
	virtual void Paint();
	virtual void OnCommand( const char *pszCommand );
	virtual void OnMousePressed( MouseCode code );
	virtual void OnMouseReleased( MouseCode code );
	virtual void OnMouseWheeled( int delta );
	virtual void OnCursorMoved( int x, int y );
	virtual void OnMouseCaptureLost() { StopDrag(); }
	virtual void OnKeyCodeTyped( KeyCode code )
	{
		// While flying these are the controls, not shortcuts
		if ( m_Drag == DRAG_NONE || code == KEY_ESCAPE )
			BaseClass::OnKeyCodeTyped( code );
	}

private:
	struct Hit_t { const sfm::DmxElement *target; std::string control; };

	SFMView_t	View();
	bool		InPicture( int x, int y );
	bool		Pick( int x, int y, Hit_t &hit );
	bool		Gizmo( Vector &origin, Vector axes[3], float &flSize );
	int			GizmoAxisAt( int x, int y );
	void		DragTo( int x, int y );
	void		StopDrag();
	void		PaintGizmo( const SFMProjection_t &proj );
	void		PaintObjects( const SFMProjection_t &proj );
	void		CameraMenu();
	void		StartFlying( Drag_t drag );
	void		Fly();
	void		ApplyFlight();
	static bool	MoveKeys( Vector &move, const QAngle &angles );

	int			m_n;
	HFont		m_hTimecode;
	CSFMButton	*m_pTools[4], *m_pTransport[8], *m_pPlay, *m_pRecord, *m_pCamera;
	Drag_t		m_Drag;
	MouseCode	m_DragButton;
	int			m_nPressX, m_nPressY, m_nAxis, m_nHoverAxis;
	int			m_nLockX, m_nLockY;		// where the hidden cursor is kept while flying, on the screen
	Vector		m_FlyOrigin;
	QAngle		m_FlyAngles;
	float		m_flFlyFov;
	bool		m_bFlyFov;
	bool		m_bUndoOpen;
	sfm::Control	m_DragControl;
	sfm::Transform	m_DragParent, m_DragWorld;
	Vector		m_DragAxes[3];
	SFMView_t	m_DragView;
};

CSFMPage *SFM_CreateViewport( int n ) { return new CSFMViewport( n ); }

CSFMViewport::CSFMViewport( int n ) : BaseClass( "Viewport", n ? "Secondary Viewport" : "Primary Viewport" ), m_n( n ), m_hTimecode( INVALID_FONT ),
	m_Drag( DRAG_NONE ), m_nAxis( -1 ), m_nHoverAxis( -1 ), m_bUndoOpen( false )
{
	m_pTools[0] = new CSFMButton( this, ICON_ARROW, "", "tool 0", "Select (Q)" );
	m_pTools[1] = new CSFMButton( this, ICON_MOVE, "", "tool 1", "Move (T)" );
	m_pTools[2] = new CSFMButton( this, ICON_ROTATE, "", "tool 2", "Rotate (R)" );
	m_pTools[3] = new CSFMButton( this, ICON_SCREEN, "", "tool 3", "Move across the screen" );
	static const struct { SFMIcon_t icon; const char *command, *tip; } transport[8] =
	{
		{ ICON_SHOT_FIRST, "start", "Start of the film" }, { ICON_SHOT_PREV, "shotfirst", "Previous cut (Up)" }, { ICON_FRAME_BACK, "frameback", "One frame back (Left)" },
		{ ICON_FRAME_NEXT, "framenext", "One frame on (Right)" }, { ICON_SHOT_NEXT, "shotlast", "Next cut (Down)" }, { ICON_SHOT_LAST, "end", "End of the film" },
	};
	for ( int i = 0; i < 6; ++i )
		m_pTransport[i] = new CSFMButton( this, transport[i].icon, "", transport[i].command, transport[i].tip );
	m_pTransport[6] = m_pTransport[7] = NULL;
	m_pRecord = new CSFMButton( this, ICON_RECORD, "", "record", "Record gameplay (not available yet)" );
	m_pRecord->SetEnabled( false );
	m_pPlay = new CSFMButton( this, ICON_PLAY, "", "play", "Play (Space)" );
	m_pCamera = new CSFMButton( this, ICON_NONE, "Work Camera", "cameramenu", "What this viewport looks through" );
}

void CSFMViewport::PerformLayout()
{
	BaseClass::PerformLayout();
	int w = GetWide(), h = GetTall(), y = h - TOOLBAR + 6;
	for ( int i = 0; i < 4; ++i )
		m_pTools[i]->SetBounds( 4 + i * 28, y, 27, 26 );
	bool bRoom = w > 620;
	int x = bRoom ? w / 2 - 132 : 124;
	for ( int i = 0; i < 3; ++i, x += 30 )
		m_pTransport[i]->SetVisible( bRoom ), m_pTransport[i]->SetBounds( x, y, 29, 26 );
	if ( !bRoom )
		x = 124;
	m_pRecord->SetVisible( bRoom );
	m_pRecord->SetBounds( x + 4, y - 2, 36, 30 );
	x += bRoom ? 41 : 4;
	m_pPlay->SetBounds( x, y - 2, 36, 30 );
	x += 42;
	for ( int i = 3; i < 6; ++i, x += 30 )
		m_pTransport[i]->SetVisible( bRoom ), m_pTransport[i]->SetBounds( x, y, 29, 26 );
	m_pCamera->SetBounds( w - 146, y, 140, 26 );
}

SFMView_t CSFMViewport::View()
{
	SFMView_t v;
	SFMEd()->GetViewportCamera( m_n, v );
	int x = v.x, y = v.y;
	ScreenToLocal( x, y );
	v.x = x;
	v.y = y;
	return v;
}

void CSFMViewport::OnThink()
{
	BaseClass::OnThink();
	CSFMEditor *pEditor = SFMEd();
	SFMViewport_t &v = pEditor->viewports[ m_n ];

	// The picture keeps the shape of the film and is centered in what's left
	int w = GetWide(), h = GetTall() - HEADER - TOOLBAR;
	int pw = w, ph = w * 9 / 16;
	if ( ph > h )
	{
		ph = h;
		pw = h * 16 / 9;
	}
	int x = ( w - pw ) / 2, y = HEADER + ( h - ph ) / 2;
	LocalToScreen( x, y );
	v.x = x;
	v.y = y;
	v.w = pw;
	v.h = ph;
	v.visible = IsVisible() && GetParent() && GetParent()->IsVisible() && SFM()->IsOpen() && SFM()->HasWorld() && pw > 7 && ph > 7;

	for ( int i = 0; i < 4; ++i )
		m_pTools[i]->SetOn( pEditor->tool == i );
	m_pPlay->SetIcon( SFM()->IsPlaying() ? ICON_PAUSE : ICON_PLAY );
	sfm::DmxElement *pCamera = pEditor->ViewportCamera( m_n );
	char sz[128];
	V_sprintf_safe( sz, "%s", pCamera ? pCamera->name.c_str() : "Work Camera" );
	m_pCamera->SetText( sz );

	Vector move;
	if ( m_Drag == DRAG_PENDING && MoveKeys( move, QAngle( 0, 0, 0 ) ) )
		StartFlying( DRAG_LOOK );		// holding a button and a key is enough, the mouse doesn't have to move first
	if ( m_Drag == DRAG_LOOK || m_Drag == DRAG_PAN )
		Fly();
}

//-----------------------------------------------------------------------------
// Flying. The view is kept here while a button is held: turning and moving happen in the
// same frame, and neither may start from a camera that doesn't know about the other yet.
//-----------------------------------------------------------------------------
bool CSFMViewport::MoveKeys( Vector &move, const QAngle &angles )
{
	Vector forward, right, up( 0, 0, 1 );
	AngleVectors( angles, &forward, &right, NULL );
	move.Init();
	bool bAny = false;
	const struct { KeyCode key; Vector dir; } keys[] =
	{
		{ KEY_W, forward }, { KEY_S, -forward }, { KEY_D, right }, { KEY_A, -right }, { KEY_Z, up }, { KEY_E, up }, { KEY_X, -up }, { KEY_C, -up },
	};
	for ( int i = 0; i < ARRAYSIZE( keys ); ++i )
	{
		if ( !input()->IsKeyDown( keys[i].key ) )
			continue;
		move += keys[i].dir;
		bAny = true;
	}
	return bAny;
}

void CSFMViewport::StartFlying( Drag_t drag )
{
	m_Drag = drag;
	SFMView_t view = View();
	m_FlyOrigin = view.origin;
	m_FlyAngles = view.angles;
	m_flFlyFov = view.fov;
	m_bFlyFov = false;
	if ( SFMEd()->ViewportCamera( m_n ) )
	{
		SFM()->GetSession().BeginUndo( "Move camera" );
		m_bUndoOpen = true;
	}
	else
		m_FlyAngles.z = 0.0f;

	// The cursor stays in the middle of the picture, where there is room in every direction
	SetCursor( dc_blank );
	m_nLockX = view.x + view.w / 2;
	m_nLockY = view.y + view.h / 2;
	LocalToScreen( m_nLockX, m_nLockY );
	surface()->SurfaceSetCursorPos( m_nLockX, m_nLockY );
}

void CSFMViewport::Fly()
{
	// Asks the system where the cursor is instead of waiting for events, which can be late or missing while keys are down
	int x, y;
	surface()->SurfaceGetCursorPos( x, y );
	int dx = x - m_nLockX, dy = y - m_nLockY;
	if ( dx || dy )
		surface()->SurfaceSetCursorPos( m_nLockX, m_nLockY );

	SFMView_t view = View();
	Vector move;
	bool bChanged = dx || dy;
	if ( m_Drag == DRAG_LOOK )
	{
		// Slower when zoomed in, so that the picture moves about as far
		float flScale = 0.15f * clamp( m_flFlyFov / 75.0f, 0.05f, 1.0f );
		m_FlyAngles.x = clamp( m_FlyAngles.x + dy * flScale, -89.0f, 89.0f );
		m_FlyAngles.y = AngleNormalize( m_FlyAngles.y - dx * flScale );
		if ( MoveKeys( move, m_FlyAngles ) )
		{
			bool bFast = input()->IsKeyDown( KEY_LSHIFT ), bSlow = input()->IsKeyDown( KEY_LCONTROL );
			VectorNormalize( move );
			m_FlyOrigin += move * sfm_flyspeed.GetFloat() * ( bFast ? 3.0f : 1.0f ) * ( bSlow ? 0.2f : 1.0f ) * MIN( gpGlobals->absoluteframetime, 0.1f );
			bChanged = true;
		}
	}
	else
	{
		Vector right, up;
		AngleVectors( m_FlyAngles, NULL, &right, &up );
		m_FlyOrigin += up * ( dy * 0.5f ) - right * ( dx * 0.5f );
	}
	if ( bChanged )
		ApplyFlight();
}

void CSFMViewport::ApplyFlight()
{
	// Always from where the drag started, so that nothing adds up
	if ( m_bUndoOpen )
		SFM()->GetSession().RevertUndo();
	SFMEd()->MoveViewportCamera( m_n, m_FlyOrigin, m_FlyAngles );
	if ( m_bFlyFov )
		SFMEd()->SetViewportFov( m_n, m_flFlyFov );
}

bool CSFMViewport::InPicture( int x, int y )
{
	SFMView_t v = View();
	return SFMEd()->viewports[ m_n ].visible && x >= v.x && y >= v.y && x < v.x + v.w && y < v.y + v.h;
}

//-----------------------------------------------------------------------------
// Picking: bones first, since that's what one wants to grab, then whole objects
//-----------------------------------------------------------------------------
bool CSFMViewport::Pick( int x, int y, Hit_t &hit )
{
	SFMProjection_t proj( View() );
	const std::vector<sfm::AnimSet> &sets = SFMEd()->AnimSets();
	const sfm::DmxElement *pLookingThrough = SFMEd()->ViewportCamera( m_n );
	const sfm::AnimSet *pSelected = SFMEd()->SelectedSet();
	Vector start, dir;
	proj.ToRay( x, y, start, dir );

	float flBest = 1e9f;
	hit.target = NULL;
	for ( size_t i = 0; i < sets.size(); ++i )
	{
		const sfm::DmxElement *pTarget = sets[i].target;
		if ( !pTarget || pTarget == pLookingThrough )
			continue;
		std::vector<sfm::Control> controls;
		CSFMEditor::PickableControls( sets[i], controls );
		if ( controls.empty() )
			continue;

		// Handles of rigs lie on top of everything
		std::set<std::string> names;
		std::string first;
		for ( size_t c = 0; c < controls.size(); ++c )
		{
			if ( !controls[c].isTransform )
				continue;
			names.insert( controls[c].name );
			if ( first.empty() )
				first = controls[c].name;
			sfm::Transform parent, world;
			float hx, hy;
			if ( controls[c].element->Elem( "rigDag" ) && SFM()->ControlWorld( controls[c], parent, world ) && proj.ToScreen( ToVector( world.pos ), hx, hy ) )
			{
				float d = sqrtf( Square( hx - x ) + Square( hy - y ) );
				if ( d < 9.0f && d * 0.01f < flBest )
				{
					flBest = d * 0.01f;
					hit.target = pTarget;
					hit.control = controls[c].name;
				}
			}
		}

		std::vector<CSFMClient::Bone_t> bones;
		Vector mins, maxs;
		if ( pTarget->type == "DmeGameModel" && SFM()->ModelBones( pTarget, bones ) )
		{
			// How far the cursor is from each bone, seen as a line to its parent
			float flNear = 16.0f;
			int nBone = -1;
			float flDepth = 0;
			for ( size_t b = 0; b < bones.size(); ++b )
			{
				float bx, by, px, py;
				if ( !proj.ToScreen( bones[b].pos, bx, by ) )
					continue;
				float d = sqrtf( Square( bx - x ) + Square( by - y ) );
				if ( d < flNear )
				{
					flNear = d;
					nBone = (int)b;
					flDepth = ( bones[b].pos - start ).Length();
				}
				int p = bones[b].parent;
				if ( p < 0 || !proj.ToScreen( bones[p].pos, px, py ) )
					continue;
				Vector2D a( px, py ), e( bx - px, by - py );
				float l = e.LengthSqr(), t = l > 0 ? clamp( ( ( x - px ) * e.x + ( y - py ) * e.y ) / l, 0.0f, 1.0f ) : 0.0f;
				d = sqrtf( Square( px + e.x * t - x ) + Square( py + e.y * t - y ) ) + 2.0f;
				if ( d < flNear )
				{
					flNear = d;
					nBone = t > 0.8f ? (int)b : p;		// a limb belongs to the joint it hangs from
					flDepth = ( bones[p].pos - start ).Length();
				}
			}
			trace_t tr;
			bool bBox = SFM()->ModelBounds( pTarget, mins, maxs ) && IntersectRayWithBox( start, dir * 10000.0f, mins, maxs, 0.0f, &tr );
			if ( nBone >= 0 && flDepth < flBest )
			{
				flBest = flDepth;
				hit.target = pTarget;
				hit.control = bones.size() > 1 && pSelected && pSelected->target == pTarget ? bones[ nBone ].name : "rootTransform";
				if ( !names.count( hit.control ) )
					hit.control = names.count( "rootTransform" ) ? "rootTransform" : first;		// a rig moves this bone
			}
			else if ( nBone < 0 && bBox && bones.size() < 3 && ( tr.endpos - start ).Length() < flBest )
			{
				flBest = ( tr.endpos - start ).Length();
				hit.target = pTarget;
				hit.control = names.count( "rootTransform" ) ? "rootTransform" : first;
			}
			continue;
		}
		sfm::Transform world;
		float sx, sy;
		if ( pTarget->type != "DmeGameModel" && SFM()->GetSession().WorldTransform( pTarget, world ) && proj.ToScreen( ToVector( world.pos ), sx, sy )
			&& fabsf( sx - x ) < 14 && fabsf( sy - y ) < 14 && ( ToVector( world.pos ) - start ).Length() < flBest )
		{
			flBest = ( ToVector( world.pos ) - start ).Length();
			hit.target = pTarget;
			hit.control.clear();
		}
	}
	return hit.target != NULL;
}

//-----------------------------------------------------------------------------
// Manipulators
//-----------------------------------------------------------------------------
bool CSFMViewport::Gizmo( Vector &origin, Vector axes[3], float &flSize )
{
	const sfm::Control *c = SFMEd()->Focus();
	sfm::Transform parent, world;
	if ( !c || SFMEd()->tool == TOOL_SELECT || !SFM()->ControlWorld( *c, parent, world ) )
		return false;
	const sfm::AnimSet *pSet = SFMEd()->SelectedSet();
	if ( pSet && pSet->target == SFMEd()->ViewportCamera( m_n ) )
		return false;		// one can't see the camera one is looking through
	origin = ToVector( world.pos );
	axes[0] = ToVector( sfm::QuatRotate( world.rot, sfm::Vec3( 1, 0, 0 ) ) );
	axes[1] = ToVector( sfm::QuatRotate( world.rot, sfm::Vec3( 0, 1, 0 ) ) );
	axes[2] = ToVector( sfm::QuatRotate( world.rot, sfm::Vec3( 0, 0, 1 ) ) );
	SFMProjection_t proj( View() );
	float x, y;
	if ( !proj.ToScreen( origin, x, y ) )
		return false;
	flSize = AXIS_PIXELS / proj.PixelsPerUnit( origin );
	return true;
}

static const int RING_POINTS = 48;
static Vector RingPoint( const Vector &origin, const Vector axes[3], int nAxis, float flSize, int i )
{
	float a = i * 2.0f * M_PI_F / RING_POINTS;
	return origin + ( axes[ ( nAxis + 1 ) % 3 ] * cosf( a ) + axes[ ( nAxis + 2 ) % 3 ] * sinf( a ) ) * flSize;
}

static float LineDistance( float x, float y, float x0, float y0, float x1, float y1 )
{
	float dx = x1 - x0, dy = y1 - y0, l = dx * dx + dy * dy;
	float t = l > 0 ? clamp( ( ( x - x0 ) * dx + ( y - y0 ) * dy ) / l, 0.0f, 1.0f ) : 0.0f;
	return sqrtf( Square( x0 + dx * t - x ) + Square( y0 + dy * t - y ) );
}

// 0-2 an axis, 3 the middle, -1 nothing
int CSFMViewport::GizmoAxisAt( int x, int y )
{
	Vector o, axes[3];
	float flSize, ox, oy;
	if ( !Gizmo( o, axes, flSize ) )
		return -1;
	SFMProjection_t proj( View() );
	proj.ToScreen( o, ox, oy );
	float flBest = 8.0f;
	int nBest = -1;
	if ( SFMEd()->tool == TOOL_SCREEN )
		return Square( x - ox ) + Square( y - oy ) < Square( 34 ) ? 3 : -1;
	if ( SFMEd()->tool == TOOL_MOVE && Square( x - ox ) + Square( y - oy ) < Square( 10 ) )
		return 3;
	for ( int a = 0; a < 3; ++a )
	{
		if ( SFMEd()->tool == TOOL_MOVE )
		{
			float ex, ey;
			if ( proj.ToScreen( o + axes[a] * flSize, ex, ey ) && LineDistance( x, y, ox, oy, ex, ey ) < flBest )
			{
				flBest = LineDistance( x, y, ox, oy, ex, ey );
				nBest = a;
			}
			continue;
		}
		float px, py, qx, qy;
		bool bPrevious = proj.ToScreen( RingPoint( o, axes, a, flSize, 0 ), px, py );
		for ( int i = 1; i <= RING_POINTS; ++i )
		{
			bool b = proj.ToScreen( RingPoint( o, axes, a, flSize, i ), qx, qy );
			if ( b && bPrevious && LineDistance( x, y, px, py, qx, qy ) < flBest )
			{
				flBest = LineDistance( x, y, px, py, qx, qy );
				nBest = a;
			}
			px = qx;
			py = qy;
			bPrevious = b;
		}
	}
	return nBest;
}

void CSFMViewport::DragTo( int x, int y )
{
	SFMProjection_t proj( m_DragView );
	Vector o = ToVector( m_DragWorld.pos );
	sfm::Transform world = m_DragWorld;

	if ( m_Drag == DRAG_ROTATE )
	{
		// The angle the cursor has gone round the center, or along it when the ring is seen from the side
		float ox, oy;
		if ( !proj.ToScreen( o, ox, oy ) )
			return;
		Vector axis = m_DragAxes[ m_nAxis ];
		Vector toEye = m_DragView.origin - o;
		VectorNormalize( toEye );
		float flFacing = DotProduct( axis, toEye ), flAngle;
		if ( fabsf( flFacing ) > 0.25f )
		{
			float a0 = atan2f( m_nPressY - oy, m_nPressX - ox ), a1 = atan2f( y - oy, x - ox );
			flAngle = -AngleNormalize( RAD2DEG( a1 - a0 ) ) * ( flFacing > 0 ? 1.0f : -1.0f );
		}
		else
		{
			Vector side = CrossProduct( axis, toEye );
			flAngle = ( ( x - m_nPressX ) * DotProduct( side, proj.right ) - ( y - m_nPressY ) * DotProduct( side, proj.up ) ) * 0.6f;
		}
		float h = DEG2RAD( flAngle ) * 0.5f, s = sinf( h );
		world.rot = sfm::QuatMul( sfm::Quat( axis.x * s, axis.y * s, axis.z * s, cosf( h ) ), m_DragWorld.rot );
	}
	else
	{
		float flUnits = 1.0f / proj.PixelsPerUnit( o );
		Vector move;
		if ( m_nAxis >= 0 && m_nAxis < 3 )
		{
			// Follow the cursor along the axis as it appears on screen
			Vector a = m_DragAxes[ m_nAxis ];
			float ox, oy, ex, ey;
			if ( !proj.ToScreen( o, ox, oy ) || !proj.ToScreen( o + a * flUnits * 50.0f, ex, ey ) )
				return;
			float dx = ( ex - ox ) / ( flUnits * 50.0f ), dy = ( ey - oy ) / ( flUnits * 50.0f );
			float l = MAX( dx * dx + dy * dy, 0.02f / ( flUnits * flUnits ) );
			move = a * ( ( ( x - m_nPressX ) * dx + ( y - m_nPressY ) * dy ) / l );
		}
		else
			move = ( proj.right * ( x - m_nPressX ) - proj.up * ( y - m_nPressY ) ) * flUnits;
		world.pos = sfm::Vec3( o.x + move.x, o.y + move.y, o.z + move.z );
	}

	// Always from where the drag started, so that nothing adds up
	SFM()->GetSession().RevertUndo();
	SFMEd()->SetTransform( m_DragControl, sfm::Concat( sfm::Inverse( m_DragParent ), world ) );
}

void CSFMViewport::StopDrag()
{
	if ( m_Drag == DRAG_LOOK || m_Drag == DRAG_PAN )
	{
		SetCursor( dc_arrow );
		int x = m_nPressX, y = m_nPressY;
		LocalToScreen( x, y );
		surface()->SurfaceSetCursorPos( x, y );
	}
	m_Drag = DRAG_NONE;
	m_nAxis = -1;
	if ( m_bUndoOpen )
	{
		m_bUndoOpen = false;
		SFM()->GetSession().EndUndo();
	}
}

void CSFMViewport::OnMousePressed( MouseCode code )
{
	RequestFocus();
	int x, y;
	input()->GetCursorPos( x, y );
	ScreenToLocal( x, y );
	if ( m_Drag != DRAG_NONE )
		return;
	if ( !SFM()->IsOpen() )
	{
		if ( code == MOUSE_LEFT && y > HEADER && y < GetTall() - TOOLBAR )
			SFM_Command( x < GetWide() / 2 ? "new" : "open" );
		return;
	}
	if ( !InPicture( x, y ) )
		return;

	m_nPressX = x;
	m_nPressY = y;
	m_DragButton = code;
	m_nAxis = code == MOUSE_LEFT ? GizmoAxisAt( x, y ) : -1;
	if ( m_nAxis >= 0 )
	{
		m_DragControl = *SFMEd()->Focus();
		float flSize;
		Vector o;
		SFM()->ControlWorld( m_DragControl, m_DragParent, m_DragWorld );
		Gizmo( o, m_DragAxes, flSize );
		m_DragView = View();
		m_Drag = SFMEd()->tool == TOOL_ROTATE ? DRAG_ROTATE : ( SFMEd()->tool == TOOL_SCREEN ? DRAG_SCREEN : DRAG_MOVE );
		SFM()->GetSession().BeginUndo( m_Drag == DRAG_ROTATE ? "Rotate" : "Move" );
		m_bUndoOpen = true;
	}
	else
		m_Drag = DRAG_PENDING;		// a click selects, dragging flies
	input()->SetMouseCapture( GetVPanel() );
}

void CSFMViewport::OnMouseReleased( MouseCode code )
{
	if ( m_Drag == DRAG_NONE || code != m_DragButton )
		return;
	bool bClick = m_Drag == DRAG_PENDING;
	StopDrag();
	input()->SetMouseCapture( NULL );
	if ( !bClick )
		return;

	Hit_t hit;
	bool bHit = Pick( m_nPressX, m_nPressY, hit );
	if ( code == MOUSE_LEFT )
	{
		if ( bHit )
			SFMEd()->SelectByTarget( hit.target, hit.control.empty() ? NULL : hit.control.c_str() );
		else
			SFMEd()->SelectNothing();
	}
	else if ( code == MOUSE_RIGHT )
	{
		if ( bHit )
			SFMEd()->SelectByTarget( hit.target, hit.control.empty() ? NULL : hit.control.c_str() );
		SFM_ShowObjectMenu( bHit );
	}
}

void CSFMViewport::OnCursorMoved( int x, int y )
{
	if ( m_Drag == DRAG_NONE )
	{
		m_nHoverAxis = InPicture( x, y ) ? GizmoAxisAt( x, y ) : -1;
		return;
	}
	if ( m_Drag == DRAG_PENDING )
	{
		if ( abs( x - m_nPressX ) + abs( y - m_nPressY ) < 5 )
			return;
		StartFlying( m_DragButton == MOUSE_MIDDLE ? DRAG_PAN : DRAG_LOOK );
		return;
	}
	if ( m_Drag != DRAG_LOOK && m_Drag != DRAG_PAN )
		DragTo( x, y );
}

void CSFMViewport::OnMouseWheeled( int delta )
{
	int x, y;
	input()->GetCursorPos( x, y );
	ScreenToLocal( x, y );
	if ( !InPicture( x, y ) && m_Drag == DRAG_NONE )
		return;
	bool bFlying = m_Drag == DRAG_LOOK || m_Drag == DRAG_PAN;
	if ( m_Drag != DRAG_NONE && m_Drag != DRAG_PENDING && !bFlying )
		return;
	if ( input()->IsKeyDown( KEY_LCONTROL ) || input()->IsKeyDown( KEY_RCONTROL ) )
	{
		sfm_flyspeed.SetValue( clamp( sfm_flyspeed.GetFloat() * ( delta > 0 ? 1.25f : 0.8f ), 5.0f, 5000.0f ) );
		SFM()->SetStatus( "Fly speed %.0f", sfm_flyspeed.GetFloat() );
		return;
	}

	// Up is closer. Steps get smaller the closer it is.
	float flFov = bFlying ? m_flFlyFov : View().fov;
	flFov = clamp( flFov * powf( 0.94f, delta ), 5.0f, 110.0f );
	if ( bFlying )
	{
		m_flFlyFov = flFov;
		m_bFlyFov = true;
		ApplyFlight();
	}
	else
	{
		SFM()->GetSession().BeginUndo( "Field of view" );
		SFMEd()->SetViewportFov( m_n, flFov );
		SFM()->GetSession().EndUndo();
	}
	SFM()->SetStatus( "Field of view %.1f", flFov );
}

//-----------------------------------------------------------------------------
// Painting. The picture itself has already been drawn by the engine.
//-----------------------------------------------------------------------------
static const Color s_AxisColors[3] = { Color( 230, 70, 60, 255 ), Color( 90, 210, 80, 255 ), Color( 80, 130, 255, 255 ) };

static void Line( const SFMProjection_t &proj, const Vector &a, const Vector &b )
{
	float x0, y0, x1, y1;
	if ( proj.ToScreen( a, x0, y0 ) && proj.ToScreen( b, x1, y1 ) )
		surface()->DrawLine( (int)x0, (int)y0, (int)x1, (int)y1 );
}

void CSFMViewport::PaintGizmo( const SFMProjection_t &proj )
{
	Vector o, axes[3];
	float flSize, ox, oy;
	if ( !Gizmo( o, axes, flSize ) || !proj.ToScreen( o, ox, oy ) )
		return;
	int nHot = m_nAxis >= 0 ? m_nAxis : m_nHoverAxis;
	Color hot( 255, 230, 60, 255 );
	if ( SFMEd()->tool == TOOL_SCREEN )
	{
		surface()->DrawSetColor( nHot >= 0 ? hot : Color( 240, 240, 240, 255 ) );
		surface()->DrawOutlinedCircle( (int)ox, (int)oy, 34, 40 );
		surface()->DrawOutlinedCircle( (int)ox, (int)oy, 33, 40 );
		surface()->DrawFilledRect( (int)ox - 3, (int)oy - 3, (int)ox + 4, (int)oy + 4 );
		return;
	}
	for ( int a = 0; a < 3; ++a )
	{
		surface()->DrawSetColor( nHot == a ? hot : s_AxisColors[a] );
		if ( SFMEd()->tool == TOOL_MOVE )
		{
			float ex, ey;
			if ( !proj.ToScreen( o + axes[a] * flSize, ex, ey ) )
				continue;
			surface()->DrawLine( (int)ox, (int)oy, (int)ex, (int)ey );
			surface()->DrawLine( (int)ox + 1, (int)oy, (int)ex + 1, (int)ey );
			surface()->DrawLine( (int)ox, (int)oy + 1, (int)ex, (int)ey + 1 );
			surface()->DrawFilledRect( (int)ex - 4, (int)ey - 4, (int)ex + 5, (int)ey + 5 );
		}
		else
		{
			// The half of the ring facing away is drawn fainter
			for ( int i = 0; i < RING_POINTS; ++i )
			{
				Vector p = RingPoint( o, axes, a, flSize, i ), q = RingPoint( o, axes, a, flSize, i + 1 );
				Color c = nHot == a ? hot : s_AxisColors[a];
				if ( DotProduct( p - o, proj.view.origin - o ) < 0 )
					c[3] = 70;
				surface()->DrawSetColor( c );
				Line( proj, p, q );
				Vector out = ( p - o ) * 0.012f, out2 = ( q - o ) * 0.012f;
				Line( proj, p + out, q + out2 );
			}
		}
	}
	if ( SFMEd()->tool == TOOL_MOVE )
	{
		surface()->DrawSetColor( nHot == 3 ? hot : Color( 240, 240, 240, 255 ) );
		surface()->DrawOutlinedRect( (int)ox - 7, (int)oy - 7, (int)ox + 8, (int)oy + 8 );
	}
}

void CSFMViewport::PaintObjects( const SFMProjection_t &proj )
{
	if ( SFM()->IsPlaying() )
		return;
	const std::vector<sfm::AnimSet> &sets = SFMEd()->AnimSets();
	const sfm::AnimSet *pSelected = SFMEd()->SelectedSet();
	const sfm::DmxElement *pThrough = SFMEd()->ViewportCamera( m_n );
	for ( size_t i = 0; i < sets.size(); ++i )
	{
		const sfm::DmxElement *t = sets[i].target;
		if ( !t || t == pThrough )
			continue;
		bool bSelected = pSelected && pSelected->element == sets[i].element;
		if ( !t->Bool( "visible", true ) )
			continue;
		if ( bSelected )
		{
			std::vector<sfm::Control> controls;
			CSFMEditor::PickableControls( sets[i], controls );
			for ( size_t c = 0; c < controls.size(); ++c )
			{
				sfm::Transform parent, world;
				float hx, hy;
				if ( !controls[c].isTransform || !controls[c].element->Elem( "rigDag" ) || !SFM()->ControlWorld( controls[c], parent, world ) ||
					 !proj.ToScreen( ToVector( world.pos ), hx, hy ) )
					continue;
				surface()->DrawSetColor( SFM_COLOR_GROUP );
				surface()->DrawOutlinedRect( (int)hx - 5, (int)hy - 5, (int)hx + 6, (int)hy + 6 );
				surface()->DrawOutlinedRect( (int)hx - 4, (int)hy - 4, (int)hx + 5, (int)hy + 5 );
			}
		}
		if ( t->type == "DmeGameModel" )
		{
			std::vector<CSFMClient::Bone_t> bones;
			if ( ( bSelected && SFMEd()->showBones ) && SFM()->ModelBones( t, bones ) )
			{
				surface()->DrawSetColor( 255, 255, 255, 110 );
				for ( size_t b = 0; b < bones.size(); ++b )
				{
					if ( bones[b].parent >= 0 )
						Line( proj, bones[b].pos, bones[ bones[b].parent ].pos );
				}
			}
			continue;
		}
		sfm::Transform world;
		float x, y;
		if ( !SFM()->GetSession().WorldTransform( t, world ) || !proj.ToScreen( ToVector( world.pos ), x, y ) )
			continue;
		bool bLight = t->type == "DmeProjectedLight";
		Color c = bSelected ? SFM_COLOR_ACCENT : ( bLight ? Color( 255, 240, 150, 220 ) : Color( 200, 200, 210, 220 ) );
		surface()->DrawSetColor( c );
		if ( bLight )
		{
			surface()->DrawOutlinedCircle( (int)x, (int)y, 8, 20 );
			surface()->DrawFilledRect( (int)x - 3, (int)y - 3, (int)x + 4, (int)y + 4 );
		}
		else
		{
			surface()->DrawOutlinedRect( (int)x - 9, (int)y - 6, (int)x + 6, (int)y + 7 );
			surface()->DrawLine( (int)x + 6, (int)y, (int)x + 12, (int)y - 5 );
			surface()->DrawLine( (int)x + 6, (int)y, (int)x + 12, (int)y + 5 );
			surface()->DrawLine( (int)x + 12, (int)y - 5, (int)x + 12, (int)y + 6 );
		}
		SFM_DrawText( m_hSmall, (int)x + 16, (int)y - 6, c, 1, sets[i].name.c_str() );
		if ( bSelected )
		{
			// What it covers
			float tx, ty, d = bLight ? MIN( t->Float( "maxDistance", 200 ), 400.0f ) : 120.0f;
			tx = tanf( DEG2RAD( t->Float( bLight ? "horizontalFOV" : "fieldOfView", 45.0f ) ) * 0.5f );
			ty = bLight ? tanf( DEG2RAD( t->Float( "verticalFOV", 45.0f ) ) * 0.5f ) : tx * 9.0f / 16.0f;
			Vector corners[4];
			for ( int k = 0; k < 4; ++k )
			{
				float sy = k == 0 || k == 3 ? 1.0f : -1.0f, sz = k < 2 ? 1.0f : -1.0f;
				sfm::Vec3 v = sfm::QuatRotate( world.rot, sfm::Vec3( d, d * tx * sy, d * ty * sz ) );
				corners[k] = ToVector( world.pos ) + ToVector( v );
			}
			surface()->DrawSetColor( 255, 255, 255, 130 );
			for ( int k = 0; k < 4; ++k )
			{
				Line( proj, ToVector( world.pos ) + ( corners[k] - ToVector( world.pos ) ) * 0.02f, corners[k] );
				Line( proj, corners[k], corners[ ( k + 1 ) % 4 ] );
			}
		}
	}

	// The selected joint
	const sfm::Control *c = SFMEd()->Focus();
	sfm::Transform parent, world;
	float x, y;
	if ( c && SFM()->ControlWorld( *c, parent, world ) && proj.ToScreen( ToVector( world.pos ), x, y ) )
	{
		surface()->DrawSetColor( 255, 255, 255, 255 );
		for ( int i = 0; i < 5; ++i )
		{
			surface()->DrawFilledRect( (int)x - i, (int)y - 4 + i, (int)x + i + 1, (int)y - 3 + i );
			surface()->DrawFilledRect( (int)x - i, (int)y + 4 - i, (int)x + i + 1, (int)y + 5 - i );
		}
	}
}

void CSFMViewport::Paint()
{
	int w, h;
	GetSize( w, h );
	const SFMViewport_t &vp = SFMEd()->viewports[ m_n ];
	surface()->DrawSetColor( SFM_COLOR_PANEL );
	surface()->DrawFilledRect( 0, 0, w, HEADER );
	surface()->DrawFilledRect( 0, h - TOOLBAR, w, h );

	surface()->DrawSetColor( 0, 0, 0, 255 );
	if ( !vp.visible )
	{
		surface()->DrawFilledRect( 0, HEADER, w, h - TOOLBAR );
		int y = HEADER + ( h - TOOLBAR - HEADER ) / 2;
		if ( !SFM()->IsOpen() && *SFM()->Status() && !V_strnicmp( SFM()->Status(), "Loading", 7 ) )
			SFM_DrawText( m_hFont, w / 2, y - 8, SFM_COLOR_TEXT, 0, SFM()->Status() );
		else if ( SFM()->IsOpen() )
			SFM_DrawText( m_hFont, w / 2, y - 8, SFM_COLOR_DIM, 0, "The map of this session isn't loaded" );
		else if ( m_n == 0 )
		{
			SFM_DrawFrame( w / 2 - 210, y - 50, w / 2 - 10, y + 50, Color( 44, 44, 44, 255 ), SFM_COLOR_LINE );
			SFM_DrawFrame( w / 2 + 10, y - 50, w / 2 + 210, y + 50, Color( 44, 44, 44, 255 ), SFM_COLOR_LINE );
			SFM_DrawText( m_hFont, w / 2 - 110, y - 8, SFM_COLOR_TEXT, 0, "New session" );
			SFM_DrawText( m_hFont, w / 2 + 110, y - 8, SFM_COLOR_TEXT, 0, "Open session" );
		}
	}
	else
	{
		SFMView_t v = View();
		SFMProjection_t proj( v );
		PaintObjects( proj );
		if ( !SFM()->IsPlaying() )
			PaintGizmo( proj );

		// Lines may stick out of the picture, so what's around it comes last
		surface()->DrawSetColor( 0, 0, 0, 255 );
		surface()->DrawFilledRect( 0, HEADER, w, v.y );
		surface()->DrawFilledRect( 0, v.y + v.h, w, h - TOOLBAR );
		surface()->DrawFilledRect( 0, v.y, v.x, v.y + v.h );
		surface()->DrawFilledRect( v.x + v.w, v.y, w, v.y + v.h );
		surface()->DrawSetColor( SFM_COLOR_PANEL );
		surface()->DrawFilledRect( 0, 0, w, HEADER );
		surface()->DrawFilledRect( 0, h - TOOLBAR, w, h );
	}

	if ( SFM()->IsOpen() )
	{
		sfm::Session &s = SFM()->GetSession();
		char sz[64];
		SFM_Timecode( SFM()->GetTime(), sz, sizeof( sz ) );
		SFM_DrawText( m_hTimecode, 12, 8, Color( 215, 215, 215, 255 ), 1, sz );
		int nShot = SFMEd()->Shot();
		if ( nShot >= 0 )
		{
			SFM_Timecode( SFM()->GetTime() - s.Shots()[ nShot ].start, sz, sizeof( sz ) );
			SFM_DrawText( m_hTimecode, w - 12, 8, Color( 215, 215, 215, 255 ), -1, sz );
			const char *pszName = *SFM()->FileName() ? V_UnqualifiedFileName( SFM()->FileName() ) : "new session";
			V_sprintf_safe( sz, "%s%s", pszName, SFM()->IsModified() ? " *" : "" );
			SFM_DrawText( m_hSmall, w / 2, 5, SFM_COLOR_TEXT, 0, sz );
			SFM_DrawText( m_hSmall, w / 2, 19, SFM_COLOR_TEXT, 0, s.Shots()[ nShot ].name.c_str() );
		}
	}
}

void CSFMViewport::CameraMenu()
{
	Menu *pMenu = new Menu( this, "CameraMenu" );
	pMenu->AddMenuItem( "Work Camera", new KeyValues( "Command", "command", "camera work" ), this );
	pMenu->AddMenuItem( "Shot camera", new KeyValues( "Command", "command", "camera shot" ), this );
	int nShot = SFMEd()->Shot();
	if ( nShot >= 0 )
	{
		pMenu->AddSeparator();
		std::vector<sfm::DmxElement *> cameras = SFM()->GetSession().Cameras( nShot );
		for ( size_t i = 0; i < cameras.size(); ++i )
		{
			char szCommand[256];
			V_sprintf_safe( szCommand, "camera other \"%s\"", cameras[i]->name.c_str() );
			pMenu->AddMenuItem( cameras[i]->name.c_str(), new KeyValues( "Command", "command", szCommand ), this );
		}
		pMenu->AddSeparator();
		if ( SFMEd()->ViewportCamera( m_n ) )
			pMenu->AddMenuItem( "Use this camera for the shot", new KeyValues( "Command", "command", "camera set" ), this );
		else
			pMenu->AddMenuItem( "New camera from this view", new KeyValues( "Command", "command", "camera new" ), this );
	}
	SFM_ShowMenu( pMenu );
}

void CSFMViewport::OnCommand( const char *pszCommand )
{
	SFMViewport_t &v = SFMEd()->viewports[ m_n ];
	CCommand args;
	args.Tokenize( pszCommand );
	const char *c = args.ArgC() ? args[0] : "", *a = args.ArgC() > 1 ? args[1] : "";
	if ( !V_stricmp( c, "tool" ) )
		SFMEd()->tool = (SFMTool_t)clamp( V_atoi( a ), 0, 3 );
	else if ( !V_stricmp( c, "cameramenu" ) )
		CameraMenu();
	else if ( !V_stricmp( c, "camera" ) )
	{
		int nShot = SFMEd()->Shot();
		sfm::Session &s = SFM()->GetSession();
		if ( !V_stricmp( a, "work" ) || !V_stricmp( a, "shot" ) )
		{
			if ( !V_stricmp( a, "work" ) && v.mode != CAMERA_WORK )
			{
				// Take over from here instead of jumping
				SFMView_t view;
				SFMEd()->GetViewportCamera( m_n, view );
				v.workOrigin = view.origin;
				v.workAngles = QAngle( view.angles.x, view.angles.y, 0 );
				v.workFov = view.fov;
			}
			v.mode = !V_stricmp( a, "work" ) ? CAMERA_WORK : CAMERA_SHOT;
		}
		else if ( !V_stricmp( a, "other" ) && args.ArgC() > 2 )
		{
			v.mode = CAMERA_OTHER;
			v.camera = args[2];
		}
		else if ( !V_stricmp( a, "set" ) && nShot >= 0 )
		{
			s.SetShotCamera( nShot, SFMEd()->ViewportCamera( m_n ) );
			SFM()->Changed();
		}
		else if ( !V_stricmp( a, "new" ) && nShot >= 0 )
		{
			SFMView_t view;
			SFMEd()->GetViewportCamera( m_n, view );
			s.BeginUndo( "Add camera" );
			sfm::DmxElement *e = s.AddCamera( nShot, "camera1" );
			if ( e )
				s.KeyTransform( nShot, e->Elem( "transform" ), SFM()->GetTime(), FromView( view.origin, view.angles ) );
			s.EndUndo();
			SFM()->Changed();
			if ( e )
			{
				v.mode = CAMERA_OTHER;
				v.camera = e->name;
			}
		}
	}
	else
		SFM_Command( pszCommand );
}
