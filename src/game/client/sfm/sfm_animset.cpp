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
// The tree: animation sets, their groups, their controls
//-----------------------------------------------------------------------------
class CSFMSetTree : public Panel
{
	DECLARE_CLASS_SIMPLE( CSFMSetTree, Panel );
public:
	enum { ROW = 17 };

	CSFMSetTree( Panel *pParent ) : BaseClass( pParent, "SetTree" ), m_nRevision( -1 ), m_nShot( -2 ), m_hFont( INVALID_FONT )
	{
		m_pBar = new ScrollBar( this, "Bar", true );
		m_pBar->AddActionSignalTarget( this );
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
				bool bOn = bSet && ( !r.group && !r.control.element ? true : m_SelectedPath == r.path );
				if ( r.control.element && bSet && controls.size() == 1 && controls[0].element == r.control.element )
					bOn = true;
				if ( bOn )
				{
					surface()->DrawSetColor( SFM_COLOR_SELECT );
					surface()->DrawFilledRect( 0, y, w, y + ROW );
				}
				int x = 8 + r.depth * 16;
				if ( r.children )
				{
					surface()->DrawSetColor( SFM_COLOR_DIM );
					surface()->DrawOutlinedRect( x, y + 4, x + 9, y + 13 );
					surface()->DrawFilledRect( x + 2, y + 8, x + 7, y + 9 );
					if ( !IsOpen( r.path ) )
						surface()->DrawFilledRect( x + 4, y + 6, x + 5, y + 11 );
				}
				SFM_DrawText( m_hFont, x + 14, y + 1, r.control.element ? SFM_COLOR_TEXT : ( r.group ? SFM_COLOR_GROUP : Color( 225, 225, 225, 255 ) ), 1, r.name.c_str() );
			}
			y += ROW;
		}
		if ( !m_Rows.Count() && SFM()->IsOpen() )
			SFM_DrawText( m_hFont, 10, 8, SFM_COLOR_DIM, 1, "Use + to add something" );
	}

	virtual void OnMousePressed( MouseCode code )
	{
		int x, y;
		input()->GetCursorPos( x, y );
		ScreenToLocal( x, y );
		int i = ( y - 3 + Scroll() ) / ROW;
		if ( y - 3 + Scroll() < 0 || i >= m_Rows.Count() )
		{
			if ( code == MOUSE_LEFT )
				SFMEd()->SelectNothing();
			return;
		}
		Row_t r = m_Rows[i];
		int bx = 8 + r.depth * 16;
		if ( code == MOUSE_LEFT && r.children && x >= bx - 3 && x < bx + 13 )
		{
			ToggleOpen( r );
			return;
		}
		Select( r );
		if ( code == MOUSE_RIGHT )
		{
			Menu *pMenu = new Menu( this, "SetMenu" );
			pMenu->AddMenuItem( "Delete", new KeyValues( "Command", "command", "delete" ), SFM_Workspace() );
			SFM_ShowMenu( pMenu );
		}
	}
	virtual void OnMouseDoublePressed( MouseCode code )
	{
		int x, y;
		input()->GetCursorPos( x, y );
		ScreenToLocal( x, y );
		int i = ( y - 3 + Scroll() ) / ROW;
		if ( code == MOUSE_LEFT && i >= 0 && i < m_Rows.Count() && m_Rows[i].children )
			ToggleOpen( m_Rows[i] );
	}
	virtual void OnMouseWheeled( int delta ) { m_pBar->SetValue( m_pBar->GetValue() - delta * ROW * 3 ); }

private:
	struct Row_t
	{
		int					depth;
		std::string			name, path;
		sfm::DmxElement		*set;
		const sfm::ControlGroup *group;		// into the editor's list, replaced together with it
		sfm::Control		control;
		bool				children;
	};

	int  Scroll()	{ return m_pBar->IsVisible() ? m_pBar->GetValue() : 0; }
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
			SFMEd()->SelectControl( r.set, r.control );
		else if ( r.group )
			SFMEd()->SelectGroup( r.set, *r.group );
		else
			SFMEd()->SelectSet( r.set );
	}
	void AddGroup( sfm::DmxElement *pSet, const sfm::ControlGroup &g, int nDepth, const std::string &path )
	{
		for ( size_t i = 0; i < g.children.size(); ++i )
		{
			const sfm::ControlGroup &c = g.children[i];
			Row_t r = Row_t();
			r.depth = nDepth;
			r.name = c.name;
			r.path = path + "/" + c.name;
			r.set = pSet;
			r.group = &c;
			r.children = !c.children.empty() || !c.controls.empty();
			m_Rows.AddToTail( r );
			if ( IsOpen( r.path ) )
				AddGroup( pSet, c, nDepth + 1, r.path );
		}
		for ( size_t i = 0; i < g.controls.size(); ++i )
		{
			Row_t r = Row_t();
			r.depth = nDepth;
			r.name = g.controls[i].name;
			r.path = path + "//" + r.name;
			r.set = pSet;
			r.control = g.controls[i];
			m_Rows.AddToTail( r );
		}
	}
	void Rebuild( const std::vector<sfm::AnimSet> &sets )
	{
		m_Rows.Purge();
		for ( size_t i = 0; i < sets.size(); ++i )
		{
			Row_t r = Row_t();
			r.name = r.path = sets[i].name;
			r.set = sets[i].element;
			r.children = true;
			m_Rows.AddToTail( r );
			if ( IsOpen( r.path ) )
				AddGroup( r.set, sets[i].root, 1, r.path );
		}
		InvalidateLayout();
	}

	ScrollBar	*m_pBar;
	CUtlVector<Row_t> m_Rows;
	std::vector<std::string> m_Open;
	std::string	m_SelectedPath;
	int			m_nRevision, m_nShot;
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
	CSFMElementPage() : BaseClass( "Elements", "Element Viewer" ), m_nRevision( -1 ), m_nSelected( -1 ), m_nLastSelection( -1 ), m_pRoot( NULL ), m_pEdit( NULL )
	{
		m_pBar = new ScrollBar( this, "Bar", true );
		new CSFMButton( this, ICON_NONE, "Session", "root", "Show the whole session" );
		new CSFMButton( this, ICON_NONE, "Selection", "selection", "Show what is selected in the viewport" );
		GetChild( 1 )->SetBounds( 4, 4, 74, 24 );
		GetChild( 2 )->SetBounds( 82, 4, 82, 24 );
	}
	virtual void OnCommand( const char *pszCommand )
	{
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
				m_pRoot = NULL;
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
		if ( !m_pEdit || !SFM()->IsOpen() )
			return;
		sfm::Session &s = SFM()->GetSession();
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
};
CSFMPage *SFM_CreateElementViewer() { return new CSFMElementPage; }
