//========= Custom Source Filmmaker ============//
//
// Purpose: The timeline: clip editor, motion editor and graph editor.
//
//==============================================//
#include "cbase.h"
#include "sfm_ui.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

using namespace vgui;

class CSFMTimeline : public CSFMPage
{
	DECLARE_CLASS_SIMPLE( CSFMTimeline, CSFMPage );
public:
	enum { TOOLBAR = 34, RULER = 19, LIST = 200, MAX_CURVES = 24 };
	enum Drag_t { DRAG_NONE, DRAG_PLAYHEAD, DRAG_VIEW, DRAG_KEYS, DRAG_SELECTION, DRAG_NEW_SELECTION, DRAG_SHOT_END, DRAG_BOX };

	CSFMTimeline();
	virtual void PerformLayout();
	virtual void OnThink();
	virtual void Paint();
	virtual void OnCommand( const char *pszCommand );
	virtual void OnMousePressed( MouseCode code );
	virtual void OnMouseReleased( MouseCode code );
	virtual void OnCursorMoved( int x, int y );
	virtual void OnMouseWheeled( int delta );
	virtual void OnMouseCaptureLost() { StopDrag(); }
	virtual void OnKeyCodeTyped( KeyCode code );

private:
	struct KeyRef_t { int curve, key; bool operator<( const KeyRef_t &o ) const { return curve != o.curve ? curve < o.curve : key < o.key; } };

	int		Left() const	{ return SFMEd()->mode == MODE_GRAPH ? LIST : 0; }
	int		Top() const		{ return TOOLBAR + RULER; }
	int		Bottom()		{ return GetTall() - RULER; }
	double	Seconds( int x ) const	{ return m_flStart + ( x - Left() ) / m_flScale; }
	int		Time( int x ) const		{ return sfm::SecondsToTime( Seconds( x ) ); }
	int		X( int t ) const		{ return Left() + RoundDoubleToInt( ( sfm::TimeToSeconds( t ) - m_flStart ) * m_flScale ); }
	static int RoundDoubleToInt( double d ) { return (int)floor( clamp( d, -1e6, 1e6 ) + 0.5 ); }
	int		Y( float v )			{ return RoundDoubleToInt( ( Top() + Bottom() ) * 0.5 - ( v - m_flMiddle ) * m_flTall ); }
	float	ValueAt( int y )		{ return (float)( m_flMiddle + ( ( Top() + Bottom() ) * 0.5 - y ) / m_flTall ); }

	void	PaintRuler( int y, bool bTop );
	void	PaintClips();
	void	PaintMotion();
	void	PaintGraph();
	void	FrameAll();
	void	UpdateCurves();
	int		SelectionHandleAt( int x );
	bool	KeyAt( int x, int y, KeyRef_t &key );
	void	StopDrag();
	void	SetMode( int nCurveMode );

	CSFMButton	*m_pModes[3], *m_pBlade, *m_pKey, *m_pCurveModes[3], *m_pSnap, *m_pFrame;
	double		m_flStart, m_flScale;		// seconds at the left edge, pixels per second
	double		m_flMiddle, m_flTall;		// value in the middle, pixels per unit
	Drag_t		m_Drag;
	int			m_nPressX, m_nPressY, m_nHandle, m_nLastX, m_nLastY, m_nDragShot;
	bool		m_bUndoOpen, m_bWasOpen;
	sfm::TimeSelection m_DragSelection;

	std::vector<sfm::Curve> m_Curves;
	std::set<int>			m_Shown;		// lines picked in the list; empty means all
	std::set<KeyRef_t>		m_Keys;			// selected
	std::vector< std::pair<KeyRef_t, sfm::CurveKey> > m_DragKeys;
	int						m_nCurvesRevision, m_nCurvesSelection, m_nCurvesShot;
};
CSFMPage *SFM_CreateTimeline() { return new CSFMTimeline; }

CSFMTimeline::CSFMTimeline() : BaseClass( "Timeline", "Timeline" ), m_flStart( 0 ), m_flScale( 100 ), m_flMiddle( 0.5 ), m_flTall( 200 ), m_Drag( DRAG_NONE ),
	m_nHandle( -1 ), m_nDragShot( -1 ), m_bUndoOpen( false ), m_bWasOpen( false ), m_nCurvesRevision( -1 ), m_nCurvesSelection( -1 ), m_nCurvesShot( -1 )
{
	m_pModes[0] = new CSFMButton( this, ICON_CLIPS, "", "mode clip", "Clip editor (F2): edits change the whole shot" );
	m_pModes[1] = new CSFMButton( this, ICON_MOTION, "", "mode motion", "Motion editor (F3): edits change the selected time" );
	m_pModes[2] = new CSFMButton( this, ICON_GRAPH, "", "mode graph", "Graph editor (F4): edits set a key at the playhead" );
	m_pBlade = new CSFMButton( this, ICON_BLADE, "", "split", "Split the shot at the playhead (B)" );
	m_pKey = new CSFMButton( this, ICON_KEY, "", "addkey", "Add a key at the playhead (M)" );
	m_pCurveModes[0] = new CSFMButton( this, ICON_LINEAR, "", "curve 0", "Selected keys: straight lines" );
	m_pCurveModes[1] = new CSFMButton( this, ICON_SPLINE, "", "curve 1", "Selected keys: smooth" );
	m_pCurveModes[2] = new CSFMButton( this, ICON_STEP, "", "curve 2", "Selected keys: hold until the next one" );
	m_pFrame = new CSFMButton( this, ICON_FRAME_ALL, "", "frame", "Show everything (F)" );
	m_pSnap = new CSFMButton( this, ICON_SNAP, "", "snap", "Snap to frames" );
}

void CSFMTimeline::PerformLayout()
{
	BaseClass::PerformLayout();
	int x = 4;
	for ( int i = 0; i < 3; ++i, x += 33 )
		m_pModes[i]->SetBounds( x, 4, 32, 26 );
	x += 14;
	m_pBlade->SetBounds( x, 4, 32, 26 );
	m_pKey->SetBounds( x, 4, 32, 26 );
	x += 46;
	for ( int i = 0; i < 3; ++i, x += 33 )
		m_pCurveModes[i]->SetBounds( x, 4, 32, 26 );
	m_pFrame->SetBounds( GetWide() - 70, 4, 32, 26 );
	m_pSnap->SetBounds( GetWide() - 36, 4, 32, 26 );
}

void CSFMTimeline::OnThink()
{
	BaseClass::OnThink();
	CSFMEditor *e = SFMEd();
	for ( int i = 0; i < 3; ++i )
	{
		m_pModes[i]->SetOn( (int)e->mode == i );
		m_pCurveModes[i]->SetVisible( e->mode == MODE_GRAPH );
	}
	m_pBlade->SetVisible( e->mode == MODE_CLIP );
	m_pKey->SetVisible( e->mode == MODE_GRAPH );
	m_pSnap->SetOn( e->snapFrames );

	if ( SFM()->IsOpen() != m_bWasOpen )
	{
		m_bWasOpen = SFM()->IsOpen();
		m_Keys.clear();
		if ( m_bWasOpen && GetWide() > 100 )
			FrameAll();
	}
	if ( e->mode == MODE_GRAPH )
		UpdateCurves();

	// Follow the playhead, a page at a time
	if ( SFM()->IsPlaying() && m_Drag == DRAG_NONE )
	{
		int x = X( SFM()->GetTime() );
		if ( x < Left() || x > GetWide() - 10 )
			m_flStart = sfm::TimeToSeconds( SFM()->GetTime() ) - 0.05 * ( GetWide() - Left() ) / m_flScale;
	}
}

static bool IsTransformCurve( const sfm::Curve &c ) { return c.name.find( "Position " ) != std::string::npos || c.name.find( "Rotation " ) != std::string::npos; }

void CSFMTimeline::FrameAll()
{
	if ( !SFM()->IsOpen() )
		return;
	sfm::Session &s = SFM()->GetSession();
	int t0 = 0, t1 = s.Duration(), nShot = SFMEd()->Shot();
	if ( SFMEd()->mode != MODE_CLIP && nShot >= 0 )
	{
		t0 = s.Shots()[ nShot ].start;
		t1 = t0 + s.Shots()[ nShot ].duration;
	}
	double len = MAX( sfm::TimeToSeconds( t1 - t0 ), 0.1 );
	m_flScale = ( GetWide() - Left() ) * 0.94 / len;
	m_flStart = sfm::TimeToSeconds( t0 ) - len * 0.03;

	if ( SFMEd()->mode != MODE_GRAPH || m_Curves.empty() )
		return;
	float lo = 1e9f, hi = -1e9f;
	int nCounted = 0;
	for ( size_t c = 0; c < m_Curves.size(); ++c )
	{
		if ( !m_Shown.empty() && !m_Shown.count( (int)c ) )
			continue;
		if ( ++nCounted > MAX_CURVES )
			break;
		if ( !IsTransformCurve( m_Curves[c] ) )
		{
			lo = MIN( lo, 0.0f );		// a slider always shows its whole range
			hi = MAX( hi, 1.0f );
		}
		for ( int i = 0; i <= 100; ++i )
		{
			float v = s.CurveValue( nShot, m_Curves[c], t0 + (int)( ( t1 - t0 ) * ( i / 100.0 ) ) );
			lo = MIN( lo, v );
			hi = MAX( hi, v );
		}
	}
	if ( hi < lo )
		return;
	m_flMiddle = ( hi + lo ) * 0.5;
	m_flTall = ( Bottom() - Top() ) * 0.8 / MAX( hi - lo, 0.2f );
}

void CSFMTimeline::UpdateCurves()
{
	int nRevision = SFM()->GetSession().Revision(), nSelection = SFMEd()->SelectionRevision(), nShot = SFMEd()->Shot();
	if ( nRevision == m_nCurvesRevision && nSelection == m_nCurvesSelection && nShot == m_nCurvesShot )
		return;
	bool bNew = nSelection != m_nCurvesSelection || nShot != m_nCurvesShot;
	m_nCurvesRevision = nRevision;
	m_nCurvesSelection = nSelection;
	m_nCurvesShot = nShot;
	m_Curves.clear();
	const std::vector<sfm::Control> &controls = SFMEd()->Controls();
	for ( size_t i = 0; i < controls.size() && m_Curves.size() < 400; ++i )
	{
		std::vector<sfm::Curve> c = SFM()->GetSession().Curves( nShot, controls[i] );
		for ( size_t k = 0; k < c.size(); ++k )
		{
			if ( !SFMEd()->ShowsCurve( c[k] ) )
				continue;
			if ( !controls[i].isTransform )
				c[k].name = controls[i].name + ( controls[i].stereo ? " " + c[k].name : "" );
			else if ( controls.size() > 1 )
				c[k].name = controls[i].name + " " + c[k].name;
			m_Curves.push_back( c[k] );
		}
	}
	if ( bNew )
	{
		m_Keys.clear();
		m_Shown.clear();
		FrameAll();
	}
}

static Color CurveColor( const sfm::Curve &c, int nIndex, bool bTransform )
{
	static const Color xyz[3] = { Color( 240, 80, 70, 255 ), Color( 70, 220, 70, 255 ), Color( 90, 120, 255, 255 ) };
	static const Color other[6] = { Color( 255, 200, 80, 255 ), Color( 90, 220, 230, 255 ), Color( 230, 120, 230, 255 ), Color( 150, 230, 90, 255 ), Color( 255, 140, 90, 255 ), Color( 160, 160, 255, 255 ) };
	return bTransform ? xyz[ c.component % 3 ] : other[ nIndex % 6 ];
}

//-----------------------------------------------------------------------------
// Painting
//-----------------------------------------------------------------------------
void CSFMTimeline::PaintRuler( int y, bool bTop )
{
	int w = GetWide();
	surface()->DrawSetColor( 34, 34, 34, 255 );
	surface()->DrawFilledRect( Left(), y, w, y + RULER );
	static const double steps[] = { 0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800, 3600 };
	double flStep = steps[ ARRAYSIZE( steps ) - 1 ];
	for ( int i = 0; i < ARRAYSIZE( steps ); ++i )
	{
		if ( steps[i] * m_flScale >= 46 )
		{
			flStep = steps[i];
			break;
		}
	}
	double flFrame = 1.0 / SFMEd()->fps;
	surface()->DrawSetColor( 80, 80, 80, 255 );
	if ( flFrame * m_flScale >= 5 )
	{
		for ( int i = (int)ceil( Seconds( Left() ) / flFrame ); i * flFrame < Seconds( w ); ++i )
		{
			int x = X( sfm::SecondsToTime( i * flFrame ) );
			surface()->DrawLine( x, bTop ? y + RULER - 4 : y, x, bTop ? y + RULER : y + 4 );
		}
	}
	for ( int i = (int)ceil( Seconds( Left() ) / flStep ); i * flStep < Seconds( w ); ++i )
	{
		int x = X( sfm::SecondsToTime( i * flStep ) );
		surface()->DrawSetColor( 130, 130, 130, 255 );
		surface()->DrawLine( x, bTop ? y + RULER - 7 : y, x, bTop ? y + RULER : y + 7 );
		char sz[32];
		V_sprintf_safe( sz, flStep < 1 ? "%.1f" : "%.0f", i * flStep );
		SFM_DrawText( m_hSmall, x + 3, y + ( bTop ? 1 : 5 ), Color( 170, 170, 170, 255 ), 1, sz );
	}
}

void CSFMTimeline::PaintClips()
{
	sfm::Session &s = SFM()->GetSession();
	int y0 = Top() + 6, y1 = MIN( y0 + 64, Bottom() - 4 );
	for ( size_t i = 0; i < s.Shots().size(); ++i )
	{
		const sfm::Shot &shot = s.Shots()[i];
		int x0 = X( shot.start ), x1 = X( shot.start + shot.duration );
		if ( x1 < 0 || x0 > GetWide() )
			continue;
		bool bActive = (int)i == SFMEd()->Shot();
		SFM_DrawFrame( x0, y0, MAX( x1 - 1, x0 + 2 ), y1, bActive ? Color( 88, 116, 152, 255 ) : Color( 62, 78, 98, 255 ), SFM_COLOR_EDGE );
		if ( x1 - x0 > 24 )
		{
			int tx = MAX( x0, 0 ) + 6;
			if ( tx + SFM_TextWidth( m_hFont, shot.name.c_str() ) < x1 )
				SFM_DrawText( m_hFont, tx, y0 + 5, Color( 235, 235, 235, 255 ), 1, shot.name.c_str() );
			char sz[96];
			V_sprintf_safe( sz, "%.2f s   %s", sfm::TimeToSeconds( shot.duration ), shot.mapName.c_str() );
			if ( tx + SFM_TextWidth( m_hSmall, sz ) < x1 )
				SFM_DrawText( m_hSmall, tx, y0 + 22, Color( 190, 200, 215, 255 ), 1, sz );
		}
	}
	int y = y1 + 8;
	for ( size_t i = 0; i < s.Sounds().size() && y + 18 < Bottom(); ++i )
	{
		const sfm::SoundCue &c = s.Sounds()[i];
		int x0 = X( c.start ), x1 = X( c.end );
		int nRow = (int)i % MAX( ( Bottom() - y1 - 12 ) / 20, 1 );
		SFM_DrawFrame( x0, y + nRow * 20, MAX( x1, x0 + 3 ), y + nRow * 20 + 18, Color( 70, 104, 74, 255 ), SFM_COLOR_EDGE );
		if ( SFM_TextWidth( m_hSmall, c.sample.c_str() ) + 8 < x1 - x0 )
			SFM_DrawText( m_hSmall, x0 + 5, y + nRow * 20 + 3, Color( 200, 225, 200, 255 ), 1, c.sample.c_str() );
	}
}

void CSFMTimeline::PaintMotion()
{
	int nShot = SFMEd()->Shot();
	if ( nShot < 0 )
		return;
	const sfm::Shot &shot = SFM()->GetSession().Shots()[ nShot ];
	int y0 = Top(), y1 = Bottom();
	int s0 = MAX( X( shot.start ), Left() ), s1 = MIN( X( shot.start + shot.duration ), GetWide() );
	surface()->DrawSetColor( 118, 118, 118, 255 );
	surface()->DrawFilledRect( s0, y0, s1, y1 );

	// Where the selected controls have keys
	const std::vector<sfm::Control> &controls = SFMEd()->Controls();
	if ( controls.size() && controls.size() <= 12 )
	{
		surface()->DrawSetColor( 70, 70, 70, 255 );
		std::set<int> marks;
		for ( size_t i = 0; i < controls.size(); ++i )
		{
			std::vector<sfm::Curve> c = SFM()->GetSession().Curves( nShot, controls[i] );
			for ( size_t k = 0; k < c.size(); ++k )
			{
				if ( c[k].component )
					continue;
				std::vector<sfm::CurveKey> keys = SFM()->GetSession().Keys( nShot, c[k] );
				for ( size_t n = 0; n < keys.size(); ++n )
					marks.insert( X( keys[n].time ) );
			}
		}
		for ( std::set<int>::iterator it = marks.begin(); it != marks.end(); ++it )
			surface()->DrawLine( *it, y1 - 14, *it, y1 );
	}

	if ( !SFMEd()->hasSelection )
	{
		SFM_DrawText( m_hFont, ( s0 + s1 ) / 2, ( y0 + y1 ) / 2 - 8, Color( 60, 60, 60, 255 ), 0, "Drag to select time. Without a selection, edits change the whole shot." );
		return;
	}
	const sfm::TimeSelection &sel = SFMEd()->selection;
	int x[4] = { X( sel.falloffIn ), X( sel.holdIn ), X( sel.holdOut ), X( sel.falloffOut ) };
	// In strips of a few pixels: every draw call is queued for the render thread (see DrawRun)
	for ( int i = MAX( x[0], Left() ); i < MIN( x[3], GetWide() ); i += 3 )
	{
		// As green as the edit will be strong, and the outline shows the same thing
		float w = sel.Weight( Time( i ) );
		int inset = (int)( ( 1.0f - ( i < x[1] ? (float)( i - x[0] ) / MAX( x[1] - x[0], 1 ) : ( i > x[2] ? (float)( x[3] - i ) / MAX( x[3] - x[2], 1 ) : 1.0f ) ) ) * 16 );
		surface()->DrawSetColor( (int)Lerp( w, 112, 74 ), (int)Lerp( w, 150, 142 ), (int)Lerp( w, 108, 70 ), 255 );
		surface()->DrawFilledRect( i, y0 + inset, MIN( i + 3, MIN( x[3], GetWide() ) ), y1 - inset );
	}
	for ( int i = 0; i < 4; ++i )
	{
		surface()->DrawSetColor( m_nHandle == i ? Color( 255, 255, 255, 255 ) : ( i == 1 || i == 2 ? Color( 220, 255, 215, 255 ) : Color( 40, 110, 40, 255 ) ) );
		surface()->DrawFilledRect( x[i], y0 + ( i == 0 || i == 3 ? 16 : 0 ), x[i] + 2, y1 - ( i == 0 || i == 3 ? 16 : 0 ) );
	}
}

// A curve goes to the renderer as one line, not as hundreds of short ones: each call is
// queued for the render thread, and a few curves of single segments fill that queue up and
// crash the material system.
static void DrawRun( std::vector<int> &xs, std::vector<int> &ys )
{
	int n = (int)xs.size();
	if ( n >= 2 )
	{
		// The poly line is closed; coming back one pixel lower makes it two pixels thick
		xs.reserve( 2 * n );
		ys.reserve( 2 * n );
		for ( int i = n - 1; i >= 0; --i )
		{
			int x = xs[i], y = ys[i] + 1;
			xs.push_back( x );
			ys.push_back( y );
		}
		surface()->DrawPolyLine( &xs[0], &ys[0], (int)xs.size() );
	}
	xs.clear();
	ys.clear();
}

void CSFMTimeline::PaintGraph()
{
	int w = GetWide(), y0 = Top(), y1 = Bottom(), nShot = SFMEd()->Shot();
	surface()->DrawSetColor( 92, 92, 92, 255 );
	surface()->DrawFilledRect( LIST, y0, w, y1 );
	if ( nShot < 0 )
		return;
	sfm::Session &s = SFM()->GetSession();

	// Value lines at round numbers
	double flStep = 0.01;
	static const double mult[3] = { 2, 2.5, 2 };
	for ( int i = 0; flStep * m_flTall < 26 && i < 40; ++i )
		flStep *= mult[ i % 3 ];
	for ( int i = (int)ceil( ValueAt( y1 ) / flStep ); i * flStep < ValueAt( y0 ); ++i )
	{
		int y = Y( (float)( i * flStep ) );
		surface()->DrawSetColor( i ? Color( 80, 80, 80, 255 ) : Color( 50, 50, 50, 255 ) );
		surface()->DrawLine( LIST, y, w, y );
	}
	for ( size_t i = 0; i < s.Shots().size(); ++i )
	{
		surface()->DrawSetColor( 40, 40, 40, 120 );
		if ( (int)i == nShot )
		{
			surface()->DrawFilledRect( LIST, y0, clamp( X( s.Shots()[i].start ), LIST, w ), y1 );
			surface()->DrawFilledRect( clamp( X( s.Shots()[i].start + s.Shots()[i].duration ), LIST, w ), y0, w, y1 );
		}
	}

	// A whole model has hundreds of lines. Drawing all of them is slow, and more than the
	// renderer can take in one frame; the list says how to pick the ones to see.
	int t0 = s.Shots()[ nShot ].start, t1 = t0 + s.Shots()[ nShot ].duration;
	int nDrawn = 0;
	for ( size_t c = 0; c < m_Curves.size(); ++c )
	{
		if ( !m_Shown.empty() && !m_Shown.count( (int)c ) )
			continue;
		if ( ++nDrawn > MAX_CURVES )
			break;
		Color color = CurveColor( m_Curves[c], (int)c, IsTransformCurve( m_Curves[c] ) );
		surface()->DrawSetColor( color );
		std::vector<int> xs, ys;
		int py = 0;
		for ( int x = MAX( LIST, X( t0 ) ); x <= MIN( w, X( t1 ) ); x += 2 )
		{
			int y = Y( s.CurveValue( nShot, m_Curves[c], clamp( Time( x ), t0, t1 ) ) );
			// Angles jump from 180 to -180; don't connect the ends
			if ( !ys.empty() && m_Curves[c].isRotation && abs( y - py ) > 300 * m_flTall )
				DrawRun( xs, ys );
			py = y;
			xs.push_back( x );
			ys.push_back( clamp( y, y0 - 50, y1 + 50 ) );
		}
		DrawRun( xs, ys );
		std::vector<sfm::CurveKey> keys = s.Keys( nShot, m_Curves[c] );
		int nLastX = -100, nLastY = -100;
		for ( size_t k = 0; k < keys.size(); ++k )
		{
			int x = X( keys[k].time ), y = Y( keys[k].value );
			if ( x < LIST - 4 || x > w + 4 || y < y0 - 4 || y > y1 + 4 )
				continue;
			KeyRef_t ref = { (int)c, (int)k };
			bool bSelected = m_Keys.count( ref ) != 0;
			// Baked curves have a key every frame; boxes on top of each other add nothing but draw calls
			if ( !bSelected && abs( x - nLastX ) < 4 && abs( y - nLastY ) < 4 )
				continue;
			nLastX = x;
			nLastY = y;
			SFM_DrawFrame( x - 3, y - 3, x + 4, y + 4, bSelected ? Color( 255, 240, 60, 255 ) : Color( 20, 20, 20, 255 ), color );
		}
	}
	for ( int i = (int)ceil( ValueAt( y1 ) / flStep ); i * flStep < ValueAt( y0 ); ++i )
	{
		char sz[32];
		V_sprintf_safe( sz, "%g", i * flStep );
		SFM_DrawText( m_hSmall, LIST + 4, Y( (float)( i * flStep ) ) - 12, Color( 225, 225, 225, 255 ), 1, sz );
	}
	if ( m_Drag == DRAG_BOX )
	{
		surface()->DrawSetColor( 255, 255, 255, 200 );
		surface()->DrawOutlinedRect( MIN( m_nPressX, m_nLastX ), MIN( m_nPressY, m_nLastY ), MAX( m_nPressX, m_nLastX ), MAX( m_nPressY, m_nLastY ) );
	}

	// The list
	surface()->DrawSetColor( SFM_COLOR_FIELD );
	surface()->DrawFilledRect( 0, TOOLBAR, LIST, GetTall() );
	const sfm::AnimSet *pSet = SFMEd()->SelectedSet();
	if ( m_Curves.empty() )
		SFM_DrawText( m_hFont, 10, TOOLBAR + 8, SFM_COLOR_DIM, 1, "Select something to animate" );
	if ( nDrawn > MAX_CURVES )
	{
		char sz[96];
		V_sprintf_safe( sz, "Showing %d of %d curves. Click names in the list to pick.", MAX_CURVES, m_Shown.empty() ? (int)m_Curves.size() : (int)m_Shown.size() );
		SFM_DrawText( m_hFont, LIST + 8, y1 - 18, Color( 255, 220, 120, 255 ), 1, sz );
	}
	else if ( pSet )
	{
		const std::vector<sfm::Control> &controls = SFMEd()->Controls();
		std::string title = controls.size() == 1 ? pSet->name + " : " + controls[0].name : pSet->name;
		SFM_DrawText( m_hFont, 8, TOOLBAR + 4, Color( 225, 225, 225, 255 ), 1, title.c_str() );
	}
	for ( size_t c = 0; c < m_Curves.size(); ++c )
	{
		int y = TOOLBAR + 22 + (int)c * 16;
		if ( y > GetTall() )
			break;
		if ( m_Shown.count( (int)c ) )
		{
			surface()->DrawSetColor( SFM_COLOR_SELECT );
			surface()->DrawFilledRect( 0, y, LIST - 1, y + 16 );
		}
		SFM_DrawText( m_hFont, 20, y + 1, CurveColor( m_Curves[c], (int)c, IsTransformCurve( m_Curves[c] ) ), 1, m_Curves[c].name.c_str() );
	}
	surface()->DrawSetColor( SFM_COLOR_EDGE );
	surface()->DrawFilledRect( LIST - 1, TOOLBAR, LIST, GetTall() );
}

void CSFMTimeline::Paint()
{
	int w = GetWide(), h = GetTall();
	surface()->DrawSetColor( 30, 30, 30, 255 );
	surface()->DrawFilledRect( 0, TOOLBAR, w, h );
	if ( !SFM()->IsOpen() )
		return;
	SFMMode_t mode = SFMEd()->mode;
	if ( mode == MODE_CLIP )
		PaintClips();
	else if ( mode == MODE_MOTION )
		PaintMotion();
	else
		PaintGraph();
	surface()->DrawSetColor( SFM_COLOR_PANEL );		// curves can stick out at the top
	surface()->DrawFilledRect( 0, 0, w, TOOLBAR );
	PaintRuler( TOOLBAR, true );
	PaintRuler( h - RULER, false );

	int x = X( SFM()->GetTime() );
	if ( x >= Left() && x < w )
	{
		surface()->DrawSetColor( 150, 190, 235, 255 );
		surface()->DrawLine( x, TOOLBAR + 8, x, h - 8 );
		for ( int i = 0; i < 6; ++i )
		{
			surface()->DrawFilledRect( x - 5 + i, TOOLBAR + 8 + i, x + 6 - i, TOOLBAR + 9 + i );
			surface()->DrawFilledRect( x - 5 + i, h - 9 - i, x + 6 - i, h - 8 - i );
		}
		surface()->DrawFilledRect( x - 5, TOOLBAR + 1, x + 6, TOOLBAR + 8 );
		surface()->DrawFilledRect( x - 5, h - 8, x + 6, h - 1 );
		char sz[32];
		V_sprintf_safe( sz, "%d", RoundFloatToInt( (float)( sfm::TimeToSeconds( SFM()->GetTime() ) * SFMEd()->fps ) ) );
		SFM_DrawText( m_hSmall, x + 5, h - RULER - 15, Color( 235, 235, 235, 255 ), 1, sz );
	}
}

//-----------------------------------------------------------------------------
// Input
//-----------------------------------------------------------------------------
int CSFMTimeline::SelectionHandleAt( int x )
{
	if ( SFMEd()->mode != MODE_MOTION || !SFMEd()->hasSelection )
		return -1;
	const sfm::TimeSelection &s = SFMEd()->selection;
	int at[4] = { s.falloffIn, s.holdIn, s.holdOut, s.falloffOut };
	static const int order[4] = { 1, 2, 0, 3 };
	int nBest = -1, nNear = 7;
	for ( int k = 0; k < 4; ++k )
	{
		int d = abs( X( at[ order[k] ] ) - x );
		if ( d < nNear )
		{
			nNear = d;
			nBest = order[k];
		}
	}
	return nBest;
}

bool CSFMTimeline::KeyAt( int x, int y, KeyRef_t &key )
{
	int nShot = SFMEd()->Shot(), nBest = 80;
	int nCounted = 0;
	for ( size_t c = 0; nShot >= 0 && c < m_Curves.size(); ++c )
	{
		if ( !m_Shown.empty() && !m_Shown.count( (int)c ) )
			continue;
		if ( ++nCounted > MAX_CURVES )
			break;
		std::vector<sfm::CurveKey> keys = SFM()->GetSession().Keys( nShot, m_Curves[c] );
		for ( size_t k = 0; k < keys.size(); ++k )
		{
			int dx = X( keys[k].time ) - x, dy = Y( keys[k].value ) - y;
			if ( dx * dx + dy * dy < nBest )
			{
				nBest = dx * dx + dy * dy;
				key.curve = (int)c;
				key.key = (int)k;
			}
		}
	}
	return nBest < 80;
}

void CSFMTimeline::StopDrag()
{
	m_Drag = DRAG_NONE;
	m_DragKeys.clear();
	if ( m_bUndoOpen )
	{
		m_bUndoOpen = false;
		SFM()->GetSession().EndUndo();
	}
}

void CSFMTimeline::OnMousePressed( MouseCode code )
{
	RequestFocus();
	if ( !SFM()->IsOpen() || m_Drag != DRAG_NONE )
		return;
	int x, y;
	input()->GetCursorPos( x, y );
	ScreenToLocal( x, y );
	m_nPressX = m_nLastX = x;
	m_nPressY = m_nLastY = y;
	bool bShift = input()->IsKeyDown( KEY_LSHIFT ) || input()->IsKeyDown( KEY_RSHIFT ) || input()->IsKeyDown( KEY_LCONTROL );
	if ( y < TOOLBAR )
		return;
	SFMMode_t mode = SFMEd()->mode;

	if ( mode == MODE_GRAPH && x < LIST )
	{
		int i = ( y - TOOLBAR - 22 ) / 16;
		if ( y < TOOLBAR + 22 || i >= (int)m_Curves.size() )
			m_Shown.clear();
		else if ( bShift )
			m_Shown.count( i ) ? (void)m_Shown.erase( i ) : (void)m_Shown.insert( i );
		else
		{
			m_Shown.clear();
			m_Shown.insert( i );
		}
		m_Keys.clear();
		return;
	}

	bool bBody = y >= Top() && y < Bottom();
	if ( code == MOUSE_MIDDLE || code == MOUSE_RIGHT )
	{
		if ( code == MOUSE_RIGHT && mode == MODE_CLIP && bBody )
		{
			SFM()->SetTime( SFMEd()->Snap( Time( x ) ) );
			Menu *pMenu = new Menu( this, "ClipMenu" );
			static const char *items[][2] = { { "Split shot here", "split" }, { "Add shot at the end", "addshot" }, { "Delete shot", "deleteshot" } };
			for ( int i = 0; i < ARRAYSIZE( items ); ++i )
				pMenu->AddMenuItem( items[i][0], new KeyValues( "Command", "command", items[i][1] ), SFM_Workspace() );
			SFM_ShowMenu( pMenu );
			return;
		}
		m_Drag = DRAG_VIEW;
	}
	else if ( !bBody )
		m_Drag = DRAG_PLAYHEAD;
	else if ( mode == MODE_CLIP )
	{
		m_Drag = DRAG_PLAYHEAD;
		sfm::Session &s = SFM()->GetSession();
		for ( size_t i = 0; i < s.Shots().size(); ++i )
		{
			if ( abs( X( s.Shots()[i].start + s.Shots()[i].duration ) - x ) < 6 && y < Top() + 72 )
			{
				m_Drag = DRAG_SHOT_END;
				m_nDragShot = (int)i;
				s.BeginUndo( "Change shot length" );
				m_bUndoOpen = true;
			}
		}
	}
	else if ( mode == MODE_MOTION )
	{
		m_nHandle = SelectionHandleAt( x );
		m_DragSelection = SFMEd()->selection;
		if ( m_nHandle >= 0 )
			m_Drag = DRAG_SELECTION;
		else if ( SFMEd()->hasSelection && !bShift && Time( x ) > SFMEd()->selection.falloffIn && Time( x ) < SFMEd()->selection.falloffOut )
		{
			m_nHandle = 4;		// all of it
			m_Drag = DRAG_SELECTION;
		}
		else
			m_Drag = DRAG_NEW_SELECTION;
	}
	else
	{
		KeyRef_t key;
		if ( KeyAt( x, y, key ) )
		{
			if ( !m_Keys.count( key ) )
			{
				if ( !bShift )
					m_Keys.clear();
				m_Keys.insert( key );
			}
			int nShot = SFMEd()->Shot();
			m_DragKeys.clear();
			for ( std::set<KeyRef_t>::iterator it = m_Keys.begin(); it != m_Keys.end(); ++it )
			{
				std::vector<sfm::CurveKey> keys = SFM()->GetSession().Keys( nShot, m_Curves[ it->curve ] );
				if ( it->key < (int)keys.size() )
					m_DragKeys.push_back( std::make_pair( *it, keys[ it->key ] ) );
			}
			m_Drag = DRAG_KEYS;
			SFM()->GetSession().BeginUndo( "Move keys" );
			m_bUndoOpen = true;
		}
		else
		{
			if ( !bShift )
				m_Keys.clear();
			m_Drag = DRAG_BOX;
		}
	}
	input()->SetMouseCapture( GetVPanel() );
	if ( m_Drag == DRAG_PLAYHEAD )
		OnCursorMoved( x, y );
}

void CSFMTimeline::OnCursorMoved( int x, int y )
{
	SFMMode_t mode = SFMEd()->mode;
	sfm::Session &s = SFM()->GetSession();
	int dx = x - m_nLastX, dy = y - m_nLastY;
	m_nLastX = x;
	m_nLastY = y;
	switch ( m_Drag )
	{
	case DRAG_NONE:
		m_nHandle = y >= Top() && y < Bottom() ? SelectionHandleAt( x ) : -1;
		SetCursor( m_nHandle >= 0 ? dc_sizewe : dc_arrow );
		if ( mode == MODE_CLIP && SFM()->IsOpen() )
		{
			for ( size_t i = 0; i < s.Shots().size(); ++i )
			{
				if ( abs( X( s.Shots()[i].start + s.Shots()[i].duration ) - x ) < 6 && y >= Top() && y < Top() + 72 )
					SetCursor( dc_sizewe );
			}
		}
		break;

	case DRAG_PLAYHEAD:
		SFM()->Play( false );
		SFM()->SetTime( SFMEd()->Snap( Time( x ) ) );
		break;

	case DRAG_VIEW:
		m_flStart -= dx / m_flScale;
		if ( mode == MODE_GRAPH )
			m_flMiddle += dy / m_flTall;
		break;

	case DRAG_SHOT_END:
		if ( m_nDragShot < (int)s.Shots().size() )
		{
			s.RevertUndo();
			s.Attach();
			s.SetShotDuration( m_nDragShot, SFMEd()->Snap( Time( x ) ) - s.Shots()[ m_nDragShot ].start );
			SFM()->Changed();
		}
		break;

	case DRAG_SELECTION:
		{
			sfm::TimeSelection n = m_DragSelection;
			int d = SFMEd()->Snap( Time( x ) - Time( m_nPressX ) );
			if ( m_nHandle == 4 )
			{
				n.falloffIn += d; n.holdIn += d; n.holdOut += d; n.falloffOut += d;
			}
			else if ( m_nHandle == 0 )
				n.falloffIn = MIN( n.falloffIn + d, n.holdIn );
			else if ( m_nHandle == 3 )
				n.falloffOut = MAX( n.falloffOut + d, n.holdOut );
			else if ( m_nHandle == 1 )
			{
				// The falloff keeps its length
				d = MIN( d, n.holdOut - n.holdIn );
				n.holdIn += d;
				n.falloffIn += d;
			}
			else
			{
				d = MAX( d, n.holdIn - n.holdOut );
				n.holdOut += d;
				n.falloffOut += d;
			}
			SFMEd()->selection = n;
		}
		break;

	case DRAG_NEW_SELECTION:
		if ( abs( x - m_nPressX ) >= 4 )
		{
			sfm::TimeSelection n;
			int a = SFMEd()->Snap( Time( MIN( x, m_nPressX ) ) ), b = SFMEd()->Snap( Time( MAX( x, m_nPressX ) ) );
			int nFalloff = sfm::TIME_UNITS_PER_SECOND / 4;
			n.holdIn = a;
			n.holdOut = b;
			n.falloffIn = a - nFalloff;
			n.falloffOut = b + nFalloff;
			SFMEd()->selection = n;
			SFMEd()->hasSelection = true;
		}
		break;

	case DRAG_KEYS:
		{
			int nShot = SFMEd()->Shot(), nTime = Time( x ) - Time( m_nPressX );
			float flValue = ValueAt( y ) - ValueAt( m_nPressY );
			bool bShift = input()->IsKeyDown( KEY_LSHIFT );
			if ( bShift )		// one direction only
				abs( x - m_nPressX ) > abs( y - m_nPressY ) ? (void)( flValue = 0 ) : (void)( nTime = 0 );
			s.RevertUndo();
			// Away from the neighbours first, so that keys next to each other can move together
			int n = (int)m_DragKeys.size();
			for ( int i = 0; i < n && nShot >= 0; ++i )
			{
				const std::pair<KeyRef_t, sfm::CurveKey> &k = m_DragKeys[ nTime > 0 ? n - 1 - i : i ];
				s.MoveKey( nShot, m_Curves[ k.first.curve ], k.first.key, SFMEd()->Snap( k.second.time + nTime ), k.second.value + flValue );
			}
			SFM()->Changed();
		}
		break;

	case DRAG_BOX:
		break;
	}
}

void CSFMTimeline::OnMouseReleased( MouseCode code )
{
	if ( m_Drag == DRAG_NONE )
		return;
	int x = m_nLastX, y = m_nLastY, nShot = SFMEd()->Shot();
	bool bClick = abs( x - m_nPressX ) < 4 && abs( y - m_nPressY ) < 4;
	if ( m_Drag == DRAG_BOX && !bClick )
	{
		int nCounted = 0;
		for ( size_t c = 0; nShot >= 0 && c < m_Curves.size(); ++c )
		{
			if ( !m_Shown.empty() && !m_Shown.count( (int)c ) )
				continue;
			if ( ++nCounted > MAX_CURVES )
				break;
			std::vector<sfm::CurveKey> keys = SFM()->GetSession().Keys( nShot, m_Curves[c] );
			for ( size_t k = 0; k < keys.size(); ++k )
			{
				int kx = X( keys[k].time ), ky = Y( keys[k].value );
				KeyRef_t ref = { (int)c, (int)k };
				if ( kx >= MIN( x, m_nPressX ) && kx <= MAX( x, m_nPressX ) && ky >= MIN( y, m_nPressY ) && ky <= MAX( y, m_nPressY ) )
					m_Keys.insert( ref );
			}
		}
	}
	else if ( bClick && ( m_Drag == DRAG_BOX || m_Drag == DRAG_NEW_SELECTION || ( m_Drag == DRAG_SELECTION && m_nHandle == 4 ) ) )
	{
		if ( m_Drag == DRAG_NEW_SELECTION )
			SFMEd()->hasSelection = false;
		SFM()->SetTime( SFMEd()->Snap( Time( x ) ) );
	}
	StopDrag();
	m_nHandle = -1;
	input()->SetMouseCapture( NULL );
}

void CSFMTimeline::OnMouseWheeled( int delta )
{
	int x, y;
	input()->GetCursorPos( x, y );
	ScreenToLocal( x, y );
	double f = delta > 0 ? 1.2 : 1.0 / 1.2;
	if ( SFMEd()->mode == MODE_GRAPH && ( input()->IsKeyDown( KEY_LCONTROL ) || input()->IsKeyDown( KEY_LSHIFT ) ) )
	{
		float v = ValueAt( y );
		m_flTall = clamp( m_flTall * f, 0.001, 100000.0 );
		m_flMiddle += v - ValueAt( y );
		return;
	}
	double t = Seconds( x );
	m_flScale = clamp( m_flScale * f, 0.05, 20000.0 );
	m_flStart += t - Seconds( x );
}

void CSFMTimeline::SetMode( int nCurveMode )
{
	int nShot = SFMEd()->Shot();
	if ( nShot < 0 || m_Keys.empty() )
	{
		SFM()->SetStatus( "Select some keys first" );
		return;
	}
	sfm::Session &s = SFM()->GetSession();
	s.BeginUndo( "Change curve" );
	for ( std::set<KeyRef_t>::iterator it = m_Keys.begin(); it != m_Keys.end(); ++it )
		s.SetKeyMode( nShot, m_Curves[ it->curve ], it->key, nCurveMode );
	s.EndUndo();
	SFM()->Changed();
}

void CSFMTimeline::OnCommand( const char *pszCommand )
{
	int nShot = SFMEd()->Shot();
	if ( !V_strnicmp( pszCommand, "curve ", 6 ) )
		SetMode( V_atoi( pszCommand + 6 ) );
	else if ( !V_stricmp( pszCommand, "frame" ) )
		FrameAll();
	else if ( !V_stricmp( pszCommand, "addkey" ) && nShot >= 0 )
	{
		sfm::Session &s = SFM()->GetSession();
		s.BeginUndo( "Add key" );
		for ( size_t c = 0; c < m_Curves.size(); ++c )
		{
			if ( m_Shown.empty() || m_Shown.count( (int)c ) )
				s.AddKey( nShot, m_Curves[c], SFM()->GetTime() );
		}
		s.EndUndo();
		m_Keys.clear();
		SFM()->Changed();
	}
	else
		SFM_Command( pszCommand );
}

void CSFMTimeline::OnKeyCodeTyped( KeyCode code )
{
	int nShot = SFMEd()->Shot();
	if ( code == KEY_F )
		FrameAll();
	else if ( code == KEY_M && SFMEd()->mode == MODE_GRAPH && !m_Shown.empty() )
		OnCommand( "addkey" );		// only the lines picked in the list
	else if ( code == KEY_DELETE && SFMEd()->mode == MODE_GRAPH && nShot >= 0 )
	{
		// Never falls through to deleting the object: the graph is what has the focus
		sfm::Session &s = SFM()->GetSession();
		s.BeginUndo( "Delete keys" );
		std::set<std::pair<const sfm::DmxElement *, int> > done;	// x, y and z share their keys
		for ( std::set<KeyRef_t>::reverse_iterator it = m_Keys.rbegin(); it != m_Keys.rend(); ++it )
		{
			if ( done.insert( std::make_pair( (const sfm::DmxElement *)m_Curves[ it->curve ].channel, it->key ) ).second )
				s.RemoveKey( nShot, m_Curves[ it->curve ], it->key );
		}
		s.EndUndo();
		m_Keys.clear();
		SFM()->Changed();
	}
	else
		BaseClass::OnKeyCodeTyped( code );
}
