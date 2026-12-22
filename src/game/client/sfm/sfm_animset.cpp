//========= Custom Source Filmmaker ============//
//
// Purpose: Animation set editor (what can be animated, presets, sliders) and the
//          element viewer (everything in the session, as it is stored).
//
//==============================================//
#include "cbase.h"
#include "sfm_ui.h"

#include <vgui_controls/TreeView.h>
#include <vgui_controls/ScrollBar.h>
#include <vgui_controls/InputDialog.h>

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

using namespace vgui;

//-----------------------------------------------------------------------------
// The tree: kinds of objects, animation sets, their groups, their controls, and the parts
// of transforms. In front of it is what can be switched: an eye for being visible, an arrow
// for being selectable in the viewport, and a box for being locked in place.
//-----------------------------------------------------------------------------
class CSFMSetTree : public Panel
{
	DECLARE_CLASS_SIMPLE( CSFMSetTree, Panel );
public:
	enum { ROW = 18, INDENT = 16, EYE_X = 5, ARROW_X = 25, TREE_X = 46 };

	CSFMSetTree( Panel *pParent ) : BaseClass( pParent, "SetTree" ), m_nRevision( -1 ), m_nShot( -2 ), m_bPressed( false ), m_bDragging( false ), m_nHover( -1 ), m_hFont( INVALID_FONT )
	{
		m_pBar = new ScrollBar( this, "Bar", true );
		m_pBar->AddActionSignalTarget( this );
		m_Open.push_back( "Cameras" );
		m_Open.push_back( "Models" );
		m_Open.push_back( "Lights" );
		m_Open.push_back( "Other" );
	}
	virtual void ApplySchemeSettings( IScheme *pScheme )
	{
		BaseClass::ApplySchemeSettings( pScheme );
		m_hFont = pScheme->GetFont( "Default", false );
		SetBgColor( SFM_COLOR_FIELD );
		SetPaintBackgroundEnabled( true );
	}
	virtual void PerformLayout()
	{
		m_pBar->SetBounds( GetWide() - 14, 0, 14, GetTall() );
		m_pBar->SetRange( 0, m_Rows.Count() * ROW + 6 );
		m_pBar->SetRangeWindow( GetTall() );
		m_pBar->SetButtonPressedScrollValue( ROW );
		m_pBar->SetVisible( m_Rows.Count() * ROW + 6 > GetTall() );
	}
	virtual void OnThink()
	{
		const std::vector<sfm::AnimSet> &sets = SFMEd()->AnimSets();
		int nRevision = SFM()->GetSession().Revision(), nShot = SFMEd()->Shot();
		if ( nRevision == m_nRevision && nShot == m_nShot )
			return;
		m_nRevision = nRevision;
		m_nShot = nShot;
		Rebuild( sets );
	}

	virtual void Paint()
	{
		int w = GetWide() - ( m_pBar->IsVisible() ? 14 : 0 );
		int y = 3 - Scroll();
		const sfm::AnimSet *pSelected = SFMEd()->SelectedSet();
		const std::vector<sfm::Control> &controls = SFMEd()->Controls();
		FOR_EACH_VEC( m_Rows, i )
		{
			const Row_t &r = m_Rows[i];
			if ( y > -ROW && y < GetTall() )
			{
				bool bSet = pSelected && pSelected->element == r.set;
				bool bOn = r.kind == ROW_SET ? bSet : ( bSet && r.kind == ROW_GROUP && m_SelectedPath == r.path );
				if ( ( r.kind == ROW_CONTROL || r.kind == ROW_PART ) && bSet && controls.size() == 1 && controls[0].element == r.control.element )
					bOn = SFMEd()->Component() == ( r.kind == ROW_PART ? r.part : -1 );
				if ( bOn )
				{
					surface()->DrawSetColor( SFM_COLOR_SELECT );
					surface()->DrawFilledRect( TREE_X - 4, y, w, y + ROW );
				}
				if ( m_bDragging && i == m_nHover )
				{
					surface()->DrawSetColor( SFM_COLOR_ACCENT );
					surface()->DrawOutlinedRect( TREE_X - 4, y, w, y + ROW );
				}
				PaintSwitches( r, y );

				int x = TREE_X + r.depth * INDENT;
				surface()->DrawSetColor( Color( 72, 72, 72, 255 ) );
				for ( int d = 1; d <= r.depth; ++d )
				{
					// Lines from the parents down
					int lx = TREE_X + ( d - 1 ) * INDENT + 5;
					if ( d == r.depth )
						surface()->DrawFilledRect( lx, y + ROW / 2, r.children ? x : x + 9, y + ROW / 2 + 1 );
					if ( d < r.depth ? ( r.lines & ( 1 << d ) ) != 0 : true )
						surface()->DrawFilledRect( lx, y, lx + 1, r.last && d == r.depth ? y + ROW / 2 : y + ROW );
				}
				if ( r.children )
				{
					surface()->DrawSetColor( SFM_COLOR_FIELD );
					surface()->DrawFilledRect( x + 1, y + 5, x + 10, y + 14 );
					surface()->DrawSetColor( SFM_COLOR_DIM );
					surface()->DrawOutlinedCircle( x + 5, y + 9, 5, 16 );
					surface()->DrawFilledRect( x + 3, y + 9, x + 8, y + 10 );
					if ( !IsOpen( r.path ) )
						surface()->DrawFilledRect( x + 5, y + 7, x + 6, y + 12 );
				}
				static const Color colors[] = { SFM_COLOR_DIM, Color( 225, 225, 225, 255 ), SFM_COLOR_TEXT, SFM_COLOR_TEXT, SFM_COLOR_TEXT };
				Color c = colors[ r.kind ];
				if ( r.control.element && r.control.element->Elem( "rigDag" ) )
					c = SFM_COLOR_GROUP;
				SFM_DrawText( m_hFont, x + 15, y + 2, c, 1, r.name.c_str() );
			}
			y += ROW;
		}
		if ( !m_Rows.Count() && SFM()->IsOpen() )
			SFM_DrawText( m_hFont, 10, 8, SFM_COLOR_DIM, 1, "Use + to add something" );
	}

	virtual void OnMousePressed( MouseCode code )
	{
		int x, y;
		int i = RowAtCursor( x, y );
		if ( i < 0 )
		{
			if ( code == MOUSE_LEFT )
				SFMEd()->SelectNothing();
			else if ( code == MOUSE_RIGHT )
				SFM_ShowObjectMenu( false );
			return;
		}
		Row_t r = m_Rows[i];
		int bx = TREE_X + r.depth * INDENT;
		if ( code == MOUSE_LEFT && r.children && x >= bx - 3 && x < bx + 13 )
		{
			ToggleOpen( r );
			return;
		}
		if ( code == MOUSE_LEFT && x < TREE_X - 4 )
		{
			Switch( r, x );
			return;
		}
		if ( r.kind == ROW_KIND )
			return;
		Select( r );
		if ( code == MOUSE_RIGHT )
		{
			SFM_ShowObjectMenu( true );
			return;
		}
		m_bPressed = code == MOUSE_LEFT && LockOf( r ) != 0;
		m_Dragged = r;
		m_nPressY = y;
		if ( m_bPressed )
			input()->SetMouseCapture( GetVPanel() );
	}
	virtual void OnCursorMoved( int x, int y )
	{
		if ( !m_bPressed )
			return;
		if ( !m_bDragging && abs( y - m_nPressY ) > 8 )
		{
			m_bDragging = true;
			SetCursor( dc_sizeall );
			SFM()->SetStatus( "Drop %s on what it should be locked to", m_Dragged.control.name.c_str() );
		}
		int i = ( y - 3 + Scroll() ) / ROW;
		m_nHover = m_bDragging && y - 3 + Scroll() >= 0 && i < m_Rows.Count() && DropTarget( m_Rows[i] ) ? i : -1;
	}
	virtual void OnMouseReleased( MouseCode code )
	{
		if ( !m_bPressed )
			return;
		input()->SetMouseCapture( NULL );
		SetCursor( dc_arrow );
		bool bDrop = m_bDragging && m_nHover >= 0 && m_nHover < m_Rows.Count();
		m_bPressed = m_bDragging = false;
		if ( !bDrop )
			return;
		const Row_t to = m_Rows[ m_nHover ];
		m_nHover = -1;
		Lock( m_Dragged, DropTarget( to ), to.kind == ROW_SET ? to.name : to.control.name );
	}
	virtual void OnMouseDoublePressed( MouseCode code )
	{
		int x, y, i = RowAtCursor( x, y );
		if ( code == MOUSE_LEFT && i >= 0 && m_Rows[i].children && x >= TREE_X )
			ToggleOpen( m_Rows[i] );
	}
	virtual void OnMouseWheeled( int delta ) { m_pBar->SetValue( m_pBar->GetValue() - delta * ROW * 3 ); }

private:
	enum Kind_t { ROW_KIND, ROW_SET, ROW_GROUP, ROW_CONTROL, ROW_PART };
	struct Row_t
	{
		Kind_t				kind;
		int					depth;
		std::string			name, path;
		sfm::DmxElement		*set, *target;
		const sfm::ControlGroup *group;		// into the editor's list, replaced together with it
		sfm::Control		control;
		int					part;			// see CSFMEditor::Component
		bool				children, last;
		int					lines;			// bits: levels above that go on below this row
	};

	int  Scroll()	{ return m_pBar->IsVisible() ? m_pBar->GetValue() : 0; }
	int  RowAtCursor( int &x, int &y )
	{
		input()->GetCursorPos( x, y );
		ScreenToLocal( x, y );
		int i = ( y - 3 + Scroll() ) / ROW;
		return y - 3 + Scroll() >= 0 && i < m_Rows.Count() ? i : -1;
	}
	bool IsOpen( const std::string &path ) { return std::find( m_Open.begin(), m_Open.end(), path ) != m_Open.end(); }
	void ToggleOpen( const Row_t &row )
	{
		std::string path = row.path;
		std::vector<std::string>::iterator it = std::find( m_Open.begin(), m_Open.end(), path );
		if ( it != m_Open.end() )
			m_Open.erase( it );
		else
			m_Open.push_back( path );
		Rebuild( SFMEd()->AnimSets() );
	}
	void Select( const Row_t &r )
	{
		m_SelectedPath = r.path;
		if ( r.control.element )
		{
			SFMEd()->SelectControl( r.set, r.control );
			if ( r.kind == ROW_PART )
				SFMEd()->SetComponent( r.part );
		}
		else if ( r.group )
			SFMEd()->SelectGroup( r.set, *r.group );
		else
			SFMEd()->SelectSet( r.set );
	}

	//--------------------------------------------------------------------------
	// Switches
	//--------------------------------------------------------------------------
	static sfm::DmxElement *TransformOf( const sfm::Control &c )
	{
		if ( !c.isTransform || !c.element )
			return NULL;
		sfm::DmxElement *ch = c.element->Elem( "positionChannel" ) ? c.element->Elem( "positionChannel" ) : c.element->Elem( "orientationChannel" );
		return ch ? ch->Elem( "toElement" ) : NULL;
	}
	// Which parts of a transform a row stands for: 1 position, 2 rotation, 3 both, 0 can't be locked
	static int LockOf( const Row_t &r )
	{
		if ( !r.control.isTransform || !r.control.element )
			return 0;
		return r.kind == ROW_CONTROL ? 3 : ( r.part == 6 ? 1 : ( r.part == 7 ? 2 : 0 ) );
	}
	static sfm::DmxElement *DropTarget( const Row_t &r )
	{
		if ( r.kind == ROW_SET )
			return r.target ? r.target->Elem( "transform" ) : NULL;
		return r.kind == ROW_CONTROL ? TransformOf( r.control ) : NULL;
	}
	void Lock( const Row_t &r, sfm::DmxElement *pTo, const std::string &toName )
	{
		int nShot = SFMEd()->Shot(), nParts = LockOf( r );
		sfm::DmxElement *pTransform = TransformOf( r.control );
		if ( nShot < 0 || !nParts || !pTransform )
			return;
		sfm::Session &s = SFM()->GetSession();
		static const char *parts[] = { "", "The position of ", "The rotation of ", "" };
		s.SetBakeRate( SFMEd()->fps );
		if ( s.Lock( nShot, r.set, pTransform, pTo, nParts ) )
			SFM()->SetStatus( "%s%s is locked %s%s from where it is now", parts[ nParts ], r.control.name.c_str(), pTo ? "to " : "in place", pTo ? toName.c_str() : "" );
		else
			SFM()->SetStatus( "%s can't be locked to %s, which moves with it", r.control.name.c_str(), toName.c_str() );
		SFM()->Changed();
	}
	void SetFlag( const std::vector<sfm::DmxElement *> &elements, const char *pszAttr, const char *pszUndo )
	{
		bool bOn = true;
		for ( size_t i = 0; i < elements.size(); ++i )
			bOn = bOn && elements[i]->Bool( pszAttr, true );
		sfm::Session &s = SFM()->GetSession();
		s.BeginUndo( pszUndo );
		for ( size_t i = 0; i < elements.size(); ++i )
		{
			if ( !elements[i]->Find( pszAttr ) )
				elements[i]->SetBool( pszAttr, true );
			s.Touch( elements[i]->Find( pszAttr ) );
			elements[i]->SetBool( pszAttr, !bOn );
		}
		s.EndUndo();
		SFM()->Changed();
	}
	// What the switch at this position is about: the object for the eye, the group for the arrow
	std::vector<sfm::DmxElement *> Switched( const Row_t &r, bool bEye ) const
	{
		std::vector<sfm::DmxElement *> out;
		if ( r.kind == ROW_GROUP && !bEye && r.group->element )
			out.push_back( r.group->element );
		const std::vector<sfm::AnimSet> &sets = SFMEd()->AnimSets();
		for ( size_t i = 0; i < sets.size(); ++i )
		{
			if ( r.kind == ROW_KIND ? r.name != KindOf( sets[i] ) : ( r.kind != ROW_SET || r.set != sets[i].element ) )
				continue;
			sfm::DmxElement *e = bEye ? sets[i].target : sets[i].root.element;
			if ( e )
				out.push_back( e );
		}
		return out;
	}
	void Switch( const Row_t &r, int x )
	{
		if ( int nParts = LockOf( r ) )
		{
			sfm::Session &s = SFM()->GetSession();
			sfm::DmxElement *pTransform = TransformOf( r.control );
			if ( ( s.LockState( SFMEd()->Shot(), pTransform ) & nParts ) == nParts )
			{
				s.SetBakeRate( SFMEd()->fps );
				s.Unlock( SFMEd()->Shot(), pTransform, nParts );
				SFM()->SetStatus( "%s is free again", r.control.name.c_str() );
				SFM()->Changed();
			}
			else
				Lock( r, NULL, "" );
			return;
		}
		bool bEye = x < ARROW_X - 2;
		std::vector<sfm::DmxElement *> elements = Switched( r, bEye );
		if ( !elements.empty() )
			SetFlag( elements, bEye ? "visible" : "selectable", bEye ? "Visibility" : "Selectable" );
	}
	void PaintSwitches( const Row_t &r, int y )
	{
		if ( int nParts = LockOf( r ) )
		{
			int nState = SFM()->GetSession().LockState( SFMEd()->Shot(), TransformOf( r.control ) );
			surface()->DrawSetColor( SFM_COLOR_DIM );
			surface()->DrawOutlinedRect( EYE_X, y + 3, EYE_X + 12, y + 15 );
			if ( nState & nParts )
			{
				surface()->DrawSetColor( SFM_COLOR_ACCENT );
				if ( ( nState & nParts ) == nParts )
					surface()->DrawFilledRect( EYE_X + 3, y + 6, EYE_X + 9, y + 12 );
				else
					surface()->DrawFilledRect( EYE_X + 3, y + 8, EYE_X + 9, y + 10 );
			}
			return;
		}
		for ( int n = 0; n < 2; ++n )
		{
			std::vector<sfm::DmxElement *> elements = Switched( r, n == 0 );
			if ( elements.empty() )
				continue;
			bool bOn = false;
			for ( size_t i = 0; i < elements.size(); ++i )
				bOn = bOn || elements[i]->Bool( n == 0 ? "visible" : "selectable", true );
			SFM_DrawIcon( n == 0 ? ICON_EYE : ICON_ARROW, n == 0 ? EYE_X - 2 : ARROW_X, y + 1, 15, bOn ? SFM_COLOR_TEXT : Color( 70, 70, 70, 255 ) );
		}
	}

	//--------------------------------------------------------------------------
	// Rows
	//--------------------------------------------------------------------------
	static const char *KindOf( const sfm::AnimSet &set )
	{
		const std::string type = set.target ? set.target->type : "";
		return type == "DmeCamera" ? "Cameras" : ( type == "DmeGameModel" ? "Models" : ( type == "DmeProjectedLight" ? "Lights" : "Other" ) );
	}
	void Add( Row_t r, int nDepth, int nLines, bool bLast )
	{
		r.depth = nDepth;
		r.lines = nLines;
		r.last = bLast;
		m_Rows.AddToTail( r );
	}
	static int Below( int nLines, int nDepth, bool bLast ) { return bLast ? nLines & ~( 1 << nDepth ) : nLines | ( 1 << nDepth ); }

	void AddControl( const Row_t &set, const sfm::Control &c, int nDepth, const std::string &path, int nLines, bool bLast )
	{
		Row_t r = set;
		r.kind = ROW_CONTROL;
		r.name = c.name;
		r.path = path + "//" + c.name;
		r.control = c;
		r.children = c.isTransform;
		Add( r, nDepth, nLines, bLast );
		if ( !c.isTransform || !IsOpen( r.path ) )
			return;
		nLines = Below( nLines, nDepth, bLast );
		const sfm::DmxElement *channels[2] = { c.element->Elem( "positionChannel" ), c.element->Elem( "orientationChannel" ) };
		for ( int n = 0; n < 2; ++n )
		{
			if ( !channels[n] )
				continue;
			bool bLastPart = n == 1 || !channels[1];
			Row_t p = r;
			p.kind = ROW_PART;
			p.part = 6 + n;
			p.name = n ? "rot" : "pos";
			p.path = r.path + "/" + p.name;
			p.children = true;
			Add( p, nDepth + 1, nLines, bLastPart );
			if ( !IsOpen( p.path ) )
				continue;
			for ( int k = 0; k < 3; ++k )
			{
				static const char *xyz[] = { "x", "y", "z" };
				Row_t q = p;
				q.part = n * 3 + k;
				q.name = xyz[k];
				q.path = p.path + "/" + xyz[k];
				q.children = false;
				Add( q, nDepth + 2, Below( nLines, nDepth + 1, bLastPart ), k == 2 );
			}
		}
	}
	void AddGroup( const Row_t &set, const sfm::ControlGroup &g, int nDepth, const std::string &path, int nLines )
	{
		std::vector<const sfm::ControlGroup *> groups;
		for ( size_t i = 0; i < g.children.size(); ++i )
		{
			// Rigs hide what they replace
			if ( g.children[i].visible )
				groups.push_back( &g.children[i] );
		}
		for ( size_t i = 0; i < groups.size(); ++i )
		{
			const sfm::ControlGroup &c = *groups[i];
			bool bLast = i + 1 == groups.size() && g.controls.empty();
			Row_t r = set;
			r.kind = ROW_GROUP;
			r.name = c.name;
			r.path = path + "/" + c.name;
			r.group = &c;
			r.children = !c.children.empty() || !c.controls.empty();
			Add( r, nDepth, nLines, bLast );
			if ( IsOpen( r.path ) )
				AddGroup( set, c, nDepth + 1, r.path, Below( nLines, nDepth, bLast ) );
		}
		for ( size_t i = 0; i < g.controls.size(); ++i )
			AddControl( set, g.controls[i], nDepth, path, nLines, i + 1 == g.controls.size() );
	}
	void Rebuild( const std::vector<sfm::AnimSet> &sets )
	{
		m_Rows.Purge();
		static const char *kinds[] = { "Cameras", "Models", "Lights", "Other" };
		for ( int k = 0; k < ARRAYSIZE( kinds ); ++k )
		{
			std::vector<const sfm::AnimSet *> members;
			for ( size_t i = 0; i < sets.size(); ++i )
			{
				if ( !V_strcmp( KindOf( sets[i] ), kinds[k] ) )
					members.push_back( &sets[i] );
			}
			if ( members.empty() )
				continue;
			Row_t top = Row_t();
			top.kind = ROW_KIND;
			top.name = top.path = kinds[k];
			top.children = true;
			Add( top, 0, 0, true );
			if ( !IsOpen( top.path ) )
				continue;
			for ( size_t i = 0; i < members.size(); ++i )
			{
				bool bLast = i + 1 == members.size();
				Row_t r = Row_t();
				r.kind = ROW_SET;
				r.name = members[i]->name;
				r.path = top.path + "/" + r.name;
				r.set = members[i]->element;
				r.target = members[i]->target;
				r.children = true;
				Add( r, 1, 0, bLast );
				if ( IsOpen( r.path ) )
					AddGroup( r, members[i]->root, 2, r.path, Below( 0, 1, bLast ) );
			}
		}
		InvalidateLayout();
	}

	ScrollBar	*m_pBar;
	CUtlVector<Row_t> m_Rows;
	std::vector<std::string> m_Open;
	std::string	m_SelectedPath;
	int			m_nRevision, m_nShot;
	bool		m_bPressed, m_bDragging;
	Row_t		m_Dragged;
	int			m_nPressY, m_nHover;
	HFont		m_hFont;
};

//-----------------------------------------------------------------------------
// Presets. A click applies one completely, dragging across it applies part of it.
//-----------------------------------------------------------------------------
class CSFMPresets : public Panel
{
	DECLARE_CLASS_SIMPLE( CSFMPresets, Panel );
public:
	enum { ROW = 19 };
	CSFMPresets( Panel *pParent ) : BaseClass( pParent, "Presets" ), m_nDrag( -1 ), m_flAmount( 0 ), m_hFont( INVALID_FONT ) {}
	virtual void ApplySchemeSettings( IScheme *pScheme )
	{
		BaseClass::ApplySchemeSettings( pScheme );
		m_hFont = pScheme->GetFont( "DefaultSmall", false );
		SetBgColor( Color( 36, 36, 36, 255 ) );
		SetPaintBackgroundEnabled( true );
	}
	virtual void Paint()
	{
		int w = GetWide();
		bool bEnabled = !SFMEd()->Controls().empty();
		for ( int i = 0; i < sfm::PRESET_COUNT; ++i )
		{
			int y = i * ROW;
			if ( i == m_nDrag )
			{
				surface()->DrawSetColor( SFM_COLOR_SELECT );
				surface()->DrawFilledRect( 0, y, (int)( w * m_flAmount ), y + ROW );
			}
			bool bBreak = i == sfm::PRESET_PLAYHEAD || i == sfm::PRESET_SMOOTH;
			surface()->DrawSetColor( bBreak ? Color( 90, 90, 90, 255 ) : Color( 50, 50, 50, 255 ) );
			surface()->DrawLine( 0, y, w, y );
			SFM_DrawText( m_hFont, w / 2, y + 3, bEnabled ? SFM_COLOR_TEXT : Color( 95, 95, 95, 255 ), 0, sfm::PresetName( i ) );
		}
	}
	virtual void OnMousePressed( MouseCode code )
	{
		int x, y;
		input()->GetCursorPos( x, y );
		ScreenToLocal( x, y );
		if ( code != MOUSE_LEFT || y / ROW >= sfm::PRESET_COUNT || SFMEd()->Controls().empty() )
			return;
		m_nDrag = y / ROW;
		m_nPressX = x;
		m_flAmount = 1.0f;
		SFM()->GetSession().BeginUndo( sfm::PresetName( m_nDrag ) );
		SFMEd()->ApplyPreset( m_nDrag, 1.0f );
		input()->SetMouseCapture( GetVPanel() );
	}
	virtual void OnCursorMoved( int x, int y )
	{
		if ( m_nDrag < 0 || abs( x - m_nPressX ) < 4 )
			return;
		m_flAmount = clamp( (float)x / MAX( GetWide(), 1 ), 0.0f, 1.0f );
		SFM()->GetSession().RevertUndo();
		SFMEd()->ApplyPreset( m_nDrag, m_flAmount );
	}
	virtual void OnMouseReleased( MouseCode code )
	{
		if ( m_nDrag < 0 )
			return;
		m_nDrag = -1;
		SFM()->GetSession().EndUndo();
		input()->SetMouseCapture( NULL );
	}
private:
	int		m_nDrag, m_nPressX;
	float	m_flAmount;
	HFont	m_hFont;
};

//-----------------------------------------------------------------------------
// Sliders of everything that's selected
//-----------------------------------------------------------------------------
class CSFMSliders : public Panel
{
	DECLARE_CLASS_SIMPLE( CSFMSliders, Panel );
public:
	enum { ROW = 19, BALANCE = 24 };
	CSFMSliders( Panel *pParent ) : BaseClass( pParent, "Sliders" ), m_nDrag( -1 ), m_bBalance( false ), m_hFont( INVALID_FONT )
	{
		m_pBar = new ScrollBar( this, "Bar", true );
	}
	virtual void ApplySchemeSettings( IScheme *pScheme )
	{
		BaseClass::ApplySchemeSettings( pScheme );
		m_hFont = pScheme->GetFont( "DefaultSmall", false );
		SetBgColor( Color( 36, 36, 36, 255 ) );
		SetPaintBackgroundEnabled( true );
	}
	virtual void OnThink()
	{
		int nTall = Rows() * ROW, nRoom = GetTall() - BALANCE;
		m_pBar->SetBounds( GetWide() - 14, BALANCE, 14, nRoom );
		m_pBar->SetRange( 0, nTall );
		m_pBar->SetRangeWindow( nRoom );
		m_pBar->SetButtonPressedScrollValue( ROW );
		m_pBar->SetVisible( nTall > nRoom );
	}
	virtual void Paint()
	{
		int w = GetWide() - ( m_pBar->IsVisible() ? 14 : 0 ), y = BALANCE - Scroll();
		const std::vector<sfm::Control> &controls = SFMEd()->Controls();
		sfm::Session &s = SFM()->GetSession();
		for ( size_t i = 0; i < controls.size(); ++i )
		{
			const sfm::Control &c = controls[i];
			for ( int nLine = 0; nLine < ( c.isTransform ? 2 : 1 ); ++nLine, y += ROW )
			{
				if ( y <= -ROW || y >= GetTall() )
					continue;
				surface()->DrawSetColor( 50, 50, 50, 255 );
				surface()->DrawLine( 0, y + ROW - 1, w, y + ROW - 1 );
				if ( c.isTransform )
				{
					std::string name = c.name + ( nLine ? " - rot" : " - pos" );
					SFM_DrawText( m_hFont, w / 2, y + 3, SFM_COLOR_TEXT, 0, name.c_str() );
					continue;
				}
				// The bar runs from where the slider rests to where it is; a stereo slider has one half per side
				float flRest = c.element->Float( "defaultValue" );
				for ( int nSide = 0; nSide < ( c.stereo ? 2 : 1 ); ++nSide )
				{
					float v = s.ControlValue( c, nSide );
					int x0 = (int)( w * MIN( v, flRest ) ), x1 = (int)( w * MAX( v, flRest ) );
					int y0 = y + ( nSide ? ROW / 2 : 1 ), y1 = y + ( c.stereo && !nSide ? ROW / 2 : ROW - 1 );
					surface()->DrawSetColor( 88, 88, 88, 255 );
					surface()->DrawFilledRect( x0, y0, x1, y1 );
					surface()->DrawSetColor( 190, 190, 190, 255 );
					int x = clamp( (int)( w * v ), 0, w - 1 );
					surface()->DrawFilledRect( x, y0, x + 1, y1 );
				}
				SFM_DrawText( m_hFont, w / 2, y + 3, m_nDrag == (int)i ? Color( 255, 255, 255, 255 ) : SFM_COLOR_TEXT, 0, c.name.c_str() );
			}
		}

		// Which side of the face the sliders move
		surface()->DrawSetColor( SFM_COLOR_PANEL );
		surface()->DrawFilledRect( 0, 0, GetWide(), BALANCE );
		SFM_DrawText( m_hFont, 6, 5, SFM_COLOR_TEXT, 1, "L" );
		SFM_DrawText( m_hFont, GetWide() - 6, 5, SFM_COLOR_TEXT, -1, "R" );
		int x0 = 20, x1 = GetWide() - 20;
		surface()->DrawSetColor( SFM_COLOR_EDGE );
		surface()->DrawFilledRect( x0, BALANCE / 2 - 1, x1, BALANCE / 2 + 1 );
		int x = x0 + (int)( ( x1 - x0 ) * ( SFMEd()->balance * 0.5f + 0.5f ) );
		SFM_DrawFrame( x - 3, 4, x + 4, BALANCE - 4, Color( 140, 140, 140, 255 ), SFM_COLOR_EDGE );
	}
	virtual void OnMousePressed( MouseCode code )
	{
		int x, y;
		input()->GetCursorPos( x, y );
		ScreenToLocal( x, y );
		if ( y < BALANCE )
		{
			m_bBalance = code == MOUSE_LEFT;
			if ( code != MOUSE_LEFT )
				SFMEd()->balance = 0;
			else
				input()->SetMouseCapture( GetVPanel() );
			OnCursorMoved( x, y );
			return;
		}
		int nRow = ( y - BALANCE + Scroll() ) / ROW;
		const std::vector<sfm::Control> &controls = SFMEd()->Controls();
		for ( size_t i = 0; i < controls.size(); ++i )
		{
			int n = controls[i].isTransform ? 2 : 1;
			if ( nRow < n )
			{
				const sfm::AnimSet *pSet = SFMEd()->SelectedSet();
				sfm::Control c = controls[i];
				if ( c.isTransform )
				{
					// Narrow the selection down to this one, with the fitting tool
					if ( pSet )
						SFMEd()->SelectControl( pSet->element, c );
					SFMEd()->tool = nRow ? TOOL_ROTATE : TOOL_MOVE;
				}
				else if ( code == MOUSE_LEFT )
				{
					m_nDrag = (int)i;
					m_Control = c;
					m_flStart[0] = SFM()->GetSession().ControlValue( c, 0 );
					m_flStart[1] = SFM()->GetSession().ControlValue( c, 1 );
					SFM()->GetSession().BeginUndo( c.name.c_str() );
					input()->SetMouseCapture( GetVPanel() );
					OnCursorMoved( x, y );
				}
				return;
			}
			nRow -= n;
		}
	}
	virtual void OnCursorMoved( int x, int y )
	{
		if ( m_bBalance )
		{
			float f = ( x - 20 ) / (float)MAX( GetWide() - 40, 1 ) * 2.0f - 1.0f;
			SFMEd()->balance = fabsf( f ) < 0.08f ? 0.0f : clamp( f, -1.0f, 1.0f );
		}
		if ( m_nDrag < 0 )
			return;
		int w = GetWide() - ( m_pBar->IsVisible() ? 14 : 0 );
		float v = clamp( (float)x / MAX( w, 1 ), 0.0f, 1.0f ), b = SFMEd()->balance;
		float flLeft = b > 0 ? 1.0f - b : 1.0f, flRight = b < 0 ? 1.0f + b : 1.0f;
		float lr[2] = { Lerp( flLeft, m_flStart[0], v ), Lerp( flRight, m_flStart[1], v ) };
		if ( !m_Control.stereo )
			lr[0] = v;
		SFM()->GetSession().RevertUndo();
		SFMEd()->SetSlider( m_Control, lr );
	}
	virtual void OnMouseReleased( MouseCode code )
	{
		if ( m_nDrag >= 0 )
			SFM()->GetSession().EndUndo();
		if ( m_nDrag >= 0 || m_bBalance )
			input()->SetMouseCapture( NULL );
		m_nDrag = -1;
		m_bBalance = false;
	}
	virtual void OnMouseWheeled( int delta ) { m_pBar->SetValue( m_pBar->GetValue() - delta * ROW * 3 ); }

private:
	int Rows()
	{
		int n = 0;
		const std::vector<sfm::Control> &controls = SFMEd()->Controls();
		for ( size_t i = 0; i < controls.size(); ++i )
			n += controls[i].isTransform ? 2 : 1;
		return n;
	}
	int Scroll() { return m_pBar->IsVisible() ? m_pBar->GetValue() : 0; }

	ScrollBar		*m_pBar;
	int				m_nDrag;
	bool			m_bBalance;
	sfm::Control	m_Control;
	float			m_flStart[2];
	HFont			m_hFont;
};

class CSFMAnimSetPage : public CSFMPage
{
	DECLARE_CLASS_SIMPLE( CSFMAnimSetPage, CSFMPage );
public:
	CSFMAnimSetPage() : BaseClass( "AnimSets", "Animation Set Editor" ), m_flSplit( 0.52f ), m_bDrag( false )
	{
		m_pAdd = new CSFMButton( this, ICON_PLUS, "", "add", "Add a model, camera or light" );
		m_pTree = new CSFMSetTree( this );
		m_pPresets = new CSFMPresets( this );
		m_pSliders = new CSFMSliders( this );
	}
	virtual void PerformLayout()
	{
		BaseClass::PerformLayout();
		int w = GetWide(), h = GetTall(), top = 34;
		m_pAdd->SetBounds( 4, 4, 38, 26 );
		int x = (int)( w * m_flSplit );
		m_pTree->SetBounds( 2, top, x - 4, h - top - 2 );
		int ph = MIN( sfm::PRESET_COUNT * CSFMPresets::ROW, ( h - top ) / 2 );
		m_pPresets->SetBounds( x + 2, top, w - x - 4, ph );
		m_pSliders->SetBounds( x + 2, top + ph + 2, w - x - 4, h - top - ph - 4 );
	}
	virtual void OnMousePressed( MouseCode code )
	{
		m_bDrag = true;
		input()->SetMouseCapture( GetVPanel() );
	}
	virtual void OnMouseReleased( MouseCode code )
	{
		m_bDrag = false;
		input()->SetMouseCapture( NULL );
	}
	virtual void OnCursorMoved( int x, int y )
	{
		SetCursor( y > 34 ? dc_sizewe : dc_arrow );
		if ( !m_bDrag )
			return;
		m_flSplit = clamp( (float)x / MAX( GetWide(), 1 ), 0.2f, 0.8f );
		InvalidateLayout();
	}
	virtual void OnCommand( const char *pszCommand )
	{
		if ( V_stricmp( pszCommand, "add" ) )
		{
			SFM_Command( pszCommand );
			return;
		}
		Menu *pMenu = new Menu( this, "AddMenu" );
		pMenu->AddMenuItem( "Model...", new KeyValues( "Command", "command", "addmodel" ), SFM_Workspace() );
		pMenu->AddMenuItem( "Camera", new KeyValues( "Command", "command", "addcamera" ), SFM_Workspace() );
		pMenu->AddMenuItem( "Light", new KeyValues( "Command", "command", "addlight" ), SFM_Workspace() );
		SFM_ShowMenu( pMenu );
	}
private:
	CSFMButton	*m_pAdd;
	CSFMSetTree	*m_pTree;
	CSFMPresets	*m_pPresets;
	CSFMSliders	*m_pSliders;
	float		m_flSplit;
	bool		m_bDrag;
};
CSFMPage *SFM_CreateAnimSetEditor() { return new CSFMAnimSetPage; }

//-----------------------------------------------------------------------------
// Element viewer. Rows are made while they are visible: sessions can hold
// hundreds of thousands of elements.
//-----------------------------------------------------------------------------
class CSFMElementPage : public CSFMPage
{
	DECLARE_CLASS_SIMPLE( CSFMElementPage, CSFMPage );
public:
	enum { ROW = 16, HEADER = 34 };
	CSFMElementPage() : BaseClass( "Elements", "Element Viewer" ), m_nRevision( -1 ), m_nSelected( -1 ), m_nLastSelection( -1 ), m_pRoot( NULL ), m_pEdit( NULL ), m_pAddTo( NULL ), m_nAddType( 0 )
	{
		s_pPage = this;
		m_pBar = new ScrollBar( this, "Bar", true );
		( new CSFMButton( this, ICON_NONE, "Session", "root", "Show the whole session" ) )->SetBounds( 4, 4, 74, 24 );
		( new CSFMButton( this, ICON_NONE, "Selection", "selection", "Show what is selected in the viewport" ) )->SetBounds( 82, 4, 82, 24 );
	}
	void Show( sfm::DmxElement *e )
	{
		m_pRoot = e;
		m_Open.clear();
		if ( e && e->Find( "materials" ) )
			m_Open.insert( "/materials" );
		m_nSelected = -1;
		m_pBar->SetValue( 0 );
		Rebuild();
	}
	static CSFMElementPage *s_pPage;

	virtual void OnCommand( const char *pszCommand )
	{
		if ( !V_strnicmp( pszCommand, "addattr ", 8 ) )
		{
			m_nAddType = V_atoi( pszCommand + 8 );
			m_pEdit = NULL;
			char szTitle[128];
			V_sprintf_safe( szTitle, "Name of the new %s", sfm::DmxAttr::TypeName( m_nAddType ) );
			InputDialog *pDialog = new InputDialog( this, "Add attribute", szTitle, m_pAddTo && m_pAddTo->type == "DmeMaterial" ? "$" : "" );
			pDialog->AddActionSignalTarget( this );
			pDialog->DoModal();
			return;
		}
		if ( !V_stricmp( pszCommand, "root" ) )
			m_pRoot = NULL;
		else if ( !V_stricmp( pszCommand, "selection" ) )
		{
			const sfm::AnimSet *pSet = SFMEd()->SelectedSet();
			if ( pSet )
				m_pRoot = pSet->target ? pSet->target : pSet->element;
		}
		m_Open.clear();
		m_nSelected = -1;
		Rebuild();
	}
	virtual void OnThink()
	{
		BaseClass::OnThink();
		int nRevision = SFM()->IsOpen() ? SFM()->GetSession().Revision() : -1;
		if ( nRevision != m_nRevision )
		{
			if ( nRevision < m_nRevision || nRevision == -1 )
				m_pRoot = m_pAddTo = NULL;
			m_nRevision = nRevision;
			Rebuild();
		}
		m_pBar->SetBounds( GetWide() - 16, HEADER, 14, GetTall() - HEADER - 2 );
		m_pBar->SetRange( 0, m_Rows.Count() * ROW + 8 );
		m_pBar->SetRangeWindow( GetTall() - HEADER );
		m_pBar->SetButtonPressedScrollValue( ROW );
	}
	virtual void Paint()
	{
		int w = GetWide() - 16;
		surface()->DrawSetColor( SFM_COLOR_FIELD );
		surface()->DrawFilledRect( 2, HEADER, w, GetTall() - 2 );
		int nFirst = MAX( ( m_pBar->GetValue() - 4 ) / ROW, 0 );
		for ( int i = nFirst; i < m_Rows.Count(); ++i )
		{
			int y = HEADER + 4 + i * ROW - m_pBar->GetValue();
			if ( y > GetTall() )
				break;
			if ( y < HEADER - 2 )
				continue;
			const Row_t &r = m_Rows[i];
			if ( i == m_nSelected )
			{
				surface()->DrawSetColor( SFM_COLOR_SELECT );
				surface()->DrawFilledRect( 2, y, w, y + ROW );
			}
			int x = 8 + r.depth * 14;
			if ( r.child || r.array )
			{
				surface()->DrawSetColor( SFM_COLOR_DIM );
				surface()->DrawOutlinedRect( x, y + 4, x + 9, y + 13 );
				surface()->DrawFilledRect( x + 2, y + 8, x + 7, y + 9 );
				if ( !IsOpen( r.path ) )
					surface()->DrawFilledRect( x + 4, y + 6, x + 5, y + 11 );
			}
			x += 14;
			x += SFM_DrawText( m_hFont, x, y + 1, SFM_COLOR_TEXT, 1, r.name.c_str() ) + 8;
			SFM_DrawText( m_hFont, x, y + 1, r.child ? SFM_COLOR_GROUP : Color( 170, 200, 150, 255 ), 1, Value( r ).c_str() );
		}
	}
	virtual void OnMousePressed( MouseCode code )
	{
		RequestFocus();
		int i = RowUnderCursor();
		if ( i < 0 )
			return;
		int x, y;
		input()->GetCursorPos( x, y );
		ScreenToLocal( x, y );
		m_nSelected = i;
		if ( code == MOUSE_RIGHT )
		{
			// The element of this row, or the one this value belongs to
			m_pAddTo = m_Rows[i].child ? m_Rows[i].child : m_Rows[i].owner;
			if ( !m_pAddTo )
				return;
			Menu *pMenu = new Menu( this, "ElementMenu" ), *pTypes = new Menu( pMenu, "Types" );
			static const struct { int type; const char *name; } types[] =
			{
				{ sfm::DMX_FLOAT, "Float" }, { sfm::DMX_INT, "Integer" }, { sfm::DMX_BOOL, "Boolean" }, { sfm::DMX_STRING, "String" },
				{ sfm::DMX_COLOR, "Color" }, { sfm::DMX_VECTOR2, "Vector2" }, { sfm::DMX_VECTOR3, "Vector3" }, { sfm::DMX_VECTOR4, "Vector4" },
			};
			for ( int k = 0; k < ARRAYSIZE( types ); ++k )
			{
				char szCommand[32];
				V_sprintf_safe( szCommand, "addattr %d", types[k].type );
				pTypes->AddMenuItem( types[k].name, new KeyValues( "Command", "command", szCommand ), this );
			}
			char szText[128];
			V_sprintf_safe( szText, "Add attribute to %s", m_pAddTo->name.empty() ? m_pAddTo->type.c_str() : m_pAddTo->name.c_str() );
			pMenu->AddCascadingMenuItem( szText, this, pTypes );
			SFM_ShowMenu( pMenu );
			return;
		}
		int bx = 8 + m_Rows[i].depth * 14;
		if ( ( m_Rows[i].child || m_Rows[i].array ) && x >= bx - 3 && x < bx + 13 )
			Toggle( i );
	}
	virtual void OnMouseDoublePressed( MouseCode code )
	{
		int i = RowUnderCursor();
		if ( i < 0 )
			return;
		if ( m_Rows[i].child || m_Rows[i].array )
		{
			Toggle( i );
			return;
		}
		const Row_t &r = m_Rows[i];
		if ( !r.attr || r.attr->IsArray() || r.attr->type == sfm::DMX_BINARY )
			return;
		m_pEdit = r.attr;
		char szTitle[256];
		V_sprintf_safe( szTitle, "%s (%s)", r.attr->name.c_str(), sfm::DmxAttr::TypeName( r.attr->type ) );
		InputDialog *pDialog = new InputDialog( this, "Change value", szTitle, Value( r ).c_str() );
		pDialog->AddActionSignalTarget( this );
		pDialog->DoModal();
	}
	virtual void OnMouseWheeled( int delta ) { m_pBar->SetValue( m_pBar->GetValue() - delta * ROW * 3 ); }

	MESSAGE_FUNC_CHARPTR( OnInput, "InputCompleted", text )
	{
		if ( !SFM()->IsOpen() )
			return;
		sfm::Session &s = SFM()->GetSession();
		if ( !m_pEdit )
		{
			if ( !m_pAddTo || !*text || ( text[0] == '$' && !text[1] ) || m_nAddType <= sfm::DMX_UNKNOWN || m_nAddType > sfm::DMX_MATRIX )
				return;
			if ( m_pAddTo->Find( text ) )
			{
				SFM()->SetStatus( "%s is there already", text );
				return;
			}
			s.BeginUndo( "Add attribute" );
			s.Touch( m_pAddTo->Get( text, m_nAddType ) );
			s.Attach();
			s.EndUndo();
			SFM()->Changed();
			SFM()->SetStatus( "Added %s. Double-click it to change its value", text );
			return;
		}
		std::vector<float> f;
		std::vector<int32_t> n;
		int nBase = m_pEdit->type, nCount = sfm::DmxAttr::Components( nBase );
		const char *p = text;
		for ( int i = 0; i < nCount; ++i )
		{
			char *pEnd;
			double v = strtod( p, &pEnd );
			if ( pEnd == p )
			{
				SFM()->SetStatus( "That needs %d number%s", nCount, nCount == 1 ? "" : "s" );
				return;
			}
			p = pEnd;
			f.push_back( (float)v );
			n.push_back( nBase == sfm::DMX_TIME ? sfm::SecondsToTime( v ) : ( nBase == sfm::DMX_COLOR ? clamp( (int)v, 0, 255 ) : (int)v ) );
		}
		s.BeginUndo( "Change value" );
		s.Touch( m_pEdit );
		if ( nBase == sfm::DMX_STRING )
			m_pEdit->strings[0] = text;
		else if ( sfm::DmxAttr::UsesFloats( nBase ) )
			m_pEdit->floats = f;
		else if ( nCount )
			m_pEdit->ints = n;
		s.Attach();
		s.EndUndo();
		SFM()->Changed();
		m_pEdit = NULL;
	}

private:
	struct Row_t
	{
		int				depth;
		std::string		name, path;
		sfm::DmxElement	*child;		// an element
		sfm::DmxElement	*owner;		// the one this is an attribute of
		sfm::DmxAttr	*attr;		// where the value is
		bool			array;
		int				index;
	};

	bool IsOpen( const std::string &path ) const { return m_Open.count( path ) != 0; }
	int RowUnderCursor()
	{
		int x, y;
		input()->GetCursorPos( x, y );
		ScreenToLocal( x, y );
		int i = ( y - HEADER - 4 + m_pBar->GetValue() ) / ROW;
		return y >= HEADER + 4 && i < m_Rows.Count() ? i : -1;
	}
	void Toggle( int i )
	{
		std::string path = m_Rows[i].path;
		if ( !m_Open.erase( path ) )
			m_Open.insert( path );
		Rebuild();
	}
	std::string Value( const Row_t &r ) const
	{
		if ( r.child )
			return r.child->type + "  \"" + r.child->name + "\"";
		if ( !r.attr )
			return "";
		char sz[256];
		if ( r.array )
		{
			V_sprintf_safe( sz, "%s [%d]", sfm::DmxAttr::TypeName( r.attr->type ), r.attr->Count() );
			return sz;
		}
		int nBase = r.attr->BaseType(), nComp = sfm::DmxAttr::Components( nBase );
		if ( nBase == sfm::DMX_ELEMENT )
			return "none";
		if ( nBase == sfm::DMX_STRING )
			return r.attr->strings[ r.index ];
		if ( nBase == sfm::DMX_BINARY )
			return "(binary)";
		std::string out;
		for ( int i = 0; i < nComp; ++i )
		{
			if ( sfm::DmxAttr::UsesFloats( nBase ) )
				V_sprintf_safe( sz, "%g", r.attr->floats[ r.index * nComp + i ] );
			else if ( nBase == sfm::DMX_TIME )
				V_sprintf_safe( sz, "%.4f", sfm::TimeToSeconds( r.attr->ints[ r.index * nComp + i ] ) );
			else
				V_sprintf_safe( sz, "%d", r.attr->ints[ r.index * nComp + i ] );
			out += ( i ? " " : "" ) + std::string( sz );
		}
		return out;
	}
	void AddElement( sfm::DmxElement *e, int nDepth, const std::string &path )
	{
		if ( nDepth > 64 || m_Rows.Count() > 50000 )
			return;
		for ( size_t i = 0; i < e->attrs.size(); ++i )
		{
			sfm::DmxAttr &a = e->attrs[i];
			Row_t r = Row_t();
			r.depth = nDepth;
			r.name = a.name;
			r.path = path + "/" + a.name;
			r.attr = &a;
			r.owner = e;
			r.array = a.IsArray();
			r.child = a.type == sfm::DMX_ELEMENT ? a.elems[0] : NULL;
			m_Rows.AddToTail( r );
			if ( !IsOpen( r.path ) )
				continue;
			if ( r.child )
				AddElement( r.child, nDepth + 1, r.path );
			else if ( r.array )
			{
				for ( int k = 0; k < a.Count() && m_Rows.Count() < 50000; ++k )
				{
					char sz[32];
					V_sprintf_safe( sz, "[%d]", k );
					Row_t item = Row_t();
					item.depth = nDepth + 1;
					item.name = sz;
					item.path = r.path + sz;
					item.attr = &a;
					item.owner = e;
					item.index = k;
					item.child = a.BaseType() == sfm::DMX_ELEMENT ? a.elems[k] : NULL;
					m_Rows.AddToTail( item );
					if ( item.child && IsOpen( item.path ) )
						AddElement( item.child, nDepth + 2, item.path );
				}
			}
		}
	}
	void Rebuild()
	{
		m_Rows.Purge();
		if ( !SFM()->IsOpen() )
			return;
		sfm::DmxElement *pRoot = m_pRoot ? m_pRoot : SFM()->GetSession().doc.root;
		if ( pRoot )
			AddElement( pRoot, 0, "" );
	}

	ScrollBar			*m_pBar;
	CUtlVector<Row_t>	m_Rows;
	std::set<std::string> m_Open;
	int					m_nRevision, m_nSelected, m_nLastSelection;
	sfm::DmxElement		*m_pRoot;
	sfm::DmxAttr		*m_pEdit;
	sfm::DmxElement		*m_pAddTo;
	int					m_nAddType;
};
CSFMElementPage *CSFMElementPage::s_pPage;

void SFM_ShowElement( sfm::DmxElement *pElement )
{
	SFM_Command( "window 3" );
	if ( CSFMElementPage::s_pPage )
		CSFMElementPage::s_pPage->Show( pElement );
}
CSFMPage *SFM_CreateElementViewer() { return new CSFMElementPage; }
