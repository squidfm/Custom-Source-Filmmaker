//========= Custom Source Filmmaker ============//
//
// Purpose: The filmmaker's main window. Covers the whole engine window from start to
//          finish: there is no game menu and no game HUD.
//
//==============================================//
#include "cbase.h"
#include "ienginevgui.h"
#include "GameUI/IGameUI.h"
#include "filesystem.h"
#include "sfm_ui.h"

#include <vgui_controls/MenuBar.h>
#include <vgui_controls/MenuButton.h>
#include <vgui_controls/MenuItem.h>
#include <vgui_controls/FileOpenDialog.h>
#include <vgui_controls/QueryBox.h>
#include <vgui_controls/Tooltip.h>
#include <vgui_controls/consoledialog.h>

float SFM_MemoryUsedMB();

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

using namespace vgui;

//-----------------------------------------------------------------------------
// Painting helpers
//-----------------------------------------------------------------------------
int SFM_TextWidth( HFont font, const char *pszText )
{
	wchar_t w[512];
	g_pVGuiLocalize->ConvertANSIToUnicode( pszText, w, sizeof( w ) );
	int wide, tall;
	surface()->GetTextSize( font, w, wide, tall );
	return wide;
}

int SFM_DrawText( HFont font, int x, int y, Color color, int nAlign, const char *pszText )
{
	wchar_t w[512];
	g_pVGuiLocalize->ConvertANSIToUnicode( pszText, w, sizeof( w ) );
	int wide, tall;
	surface()->GetTextSize( font, w, wide, tall );
	if ( nAlign < 0 )
		x -= wide;
	else if ( nAlign == 0 )
		x -= wide / 2;
	surface()->DrawSetTextFont( font );
	surface()->DrawSetTextColor( color );
	surface()->DrawSetTextPos( x, y );
	surface()->DrawPrintText( w, V_wcslen( w ) );
	return wide;
}

void SFM_DrawFrame( int x0, int y0, int x1, int y1, Color fill, Color edge )
{
	surface()->DrawSetColor( fill );
	surface()->DrawFilledRect( x0, y0, x1, y1 );
	surface()->DrawSetColor( edge );
	surface()->DrawOutlinedRect( x0, y0, x1, y1 );
}

void SFM_Timecode( int nTime, char *pszOut, int nSize )
{
	int ms = ( MAX( nTime, 0 ) + 5 ) / 10;
	V_snprintf( pszOut, nSize, "%02d:%02d:%02d.%03d", ms / 3600000, ms / 60000 % 60, ms / 1000 % 60, ms % 1000 );
}

static void Rect( float x0, float y0, float x1, float y1 )
{
	surface()->DrawFilledRect( RoundFloatToInt( x0 ), RoundFloatToInt( y0 ), RoundFloatToInt( x1 ), RoundFloatToInt( y1 ) );
}

// A triangle pointing right (1), left (-1), down (2) or up (-2)
static void Triangle( float x0, float y0, float x1, float y1, int nDir )
{
	bool bSide = abs( nDir ) == 1;
	int n = RoundFloatToInt( bSide ? x1 - x0 : y1 - y0 );
	for ( int i = 0; i < n; ++i )
	{
		float f = ( i + 0.5f ) / n;
		float half = ( nDir > 0 ? 1.0f - f : f ) * 0.5f;
		if ( bSide )
			Rect( x0 + i, y0 + ( y1 - y0 ) * ( 0.5f - half ), x0 + i + 1, y0 + ( y1 - y0 ) * ( 0.5f + half ) );
		else
			Rect( x0 + ( x1 - x0 ) * ( 0.5f - half ), y0 + i, x0 + ( x1 - x0 ) * ( 0.5f + half ), y0 + i + 1 );
	}
}

static void Stroke( float x0, float y0, float x1, float y1 )
{
	// two pixels wide
	int nSteep = fabsf( y1 - y0 ) > fabsf( x1 - x0 );
	surface()->DrawLine( RoundFloatToInt( x0 ), RoundFloatToInt( y0 ), RoundFloatToInt( x1 ), RoundFloatToInt( y1 ) );
	surface()->DrawLine( RoundFloatToInt( x0 ) + nSteep, RoundFloatToInt( y0 ) + !nSteep, RoundFloatToInt( x1 ) + nSteep, RoundFloatToInt( y1 ) + !nSteep );
}

static void Arc( float cx, float cy, float r, float a0, float a1 )
{
	const int n = 20;
	for ( int i = 0; i < n; ++i )
	{
		float a = DEG2RAD( a0 + ( a1 - a0 ) * i / n ), b = DEG2RAD( a0 + ( a1 - a0 ) * ( i + 1 ) / n );
		Stroke( cx + cosf( a ) * r, cy + sinf( a ) * r, cx + cosf( b ) * r, cy + sinf( b ) * r );
	}
}

void SFM_DrawIcon( SFMIcon_t icon, int x, int y, int size, Color color )
{
	surface()->DrawSetColor( color );
	float s = size / 16.0f, X = x, Y = y;
	#define PX( v ) ( X + ( v ) * s )
	#define PY( v ) ( Y + ( v ) * s )
	switch ( icon )
	{
	case ICON_ARROW:
		for ( int i = 0; i < RoundFloatToInt( 11 * s ); ++i )
			Rect( PX( 4 ), PY( 2 ) + i, PX( 4 ) + i * 0.75f + 1, PY( 2 ) + i + 1 );
		Stroke( PX( 7 ), PY( 10 ), PX( 9 ), PY( 14 ) );
		break;
	case ICON_MOVE:
		Rect( PX( 7 ), PY( 3 ), PX( 9 ), PY( 13 ) );
		Rect( PX( 3 ), PY( 7 ), PX( 13 ), PY( 9 ) );
		Triangle( PX( 5 ), PY( 0 ), PX( 11 ), PY( 3 ), -2 );
		Triangle( PX( 5 ), PY( 13 ), PX( 11 ), PY( 16 ), 2 );
		Triangle( PX( 0 ), PY( 5 ), PX( 3 ), PY( 11 ), -1 );
		Triangle( PX( 13 ), PY( 5 ), PX( 16 ), PY( 11 ), 1 );
		break;
	case ICON_ROTATE:
		Arc( PX( 8 ), PY( 8 ), 5.5f * s, -60, 210 );
		Triangle( PX( 6 ), PY( 0 ), PX( 11 ), PY( 6 ), 1 );
		break;
	case ICON_SCREEN:
		Arc( PX( 8 ), PY( 8 ), 6 * s, 0, 360 );
		Rect( PX( 6.5f ), PY( 6.5f ), PX( 9.5f ), PY( 9.5f ) );
		break;
	case ICON_PLAY:
		Triangle( PX( 4 ), PY( 2 ), PX( 14 ), PY( 14 ), 1 );
		break;
	case ICON_PAUSE:
		Rect( PX( 4 ), PY( 3 ), PX( 7 ), PY( 13 ) );
		Rect( PX( 9 ), PY( 3 ), PX( 12 ), PY( 13 ) );
		break;
	case ICON_RECORD:
		for ( int i = -5; i <= 5; ++i )
		{
			float w = sqrtf( 30.0f - i * i ) * s;
			Rect( PX( 8 ) - w, PY( 8 + i ), PX( 8 ) + w, PY( 8 + i + 1 ) );
		}
		break;
	case ICON_SHOT_FIRST:
		Triangle( PX( 1 ), PY( 3 ), PX( 8 ), PY( 13 ), -1 );
		Triangle( PX( 8 ), PY( 3 ), PX( 15 ), PY( 13 ), -1 );
		break;
	case ICON_SHOT_LAST:
		Triangle( PX( 1 ), PY( 3 ), PX( 8 ), PY( 13 ), 1 );
		Triangle( PX( 8 ), PY( 3 ), PX( 15 ), PY( 13 ), 1 );
		break;
	case ICON_SHOT_PREV:
		Rect( PX( 6 ), PY( 3 ), PX( 8 ), PY( 13 ) );
		Rect( PX( 6 ), PY( 3 ), PX( 11 ), PY( 5 ) );
		Rect( PX( 6 ), PY( 11 ), PX( 11 ), PY( 13 ) );
		break;
	case ICON_SHOT_NEXT:
		Rect( PX( 8 ), PY( 3 ), PX( 10 ), PY( 13 ) );
		Rect( PX( 5 ), PY( 3 ), PX( 10 ), PY( 5 ) );
		Rect( PX( 5 ), PY( 11 ), PX( 10 ), PY( 13 ) );
		break;
	case ICON_FRAME_BACK:
		Rect( PX( 3 ), PY( 3 ), PX( 5 ), PY( 13 ) );
		Triangle( PX( 5 ), PY( 3 ), PX( 13 ), PY( 13 ), -1 );
		break;
	case ICON_FRAME_NEXT:
		Rect( PX( 11 ), PY( 3 ), PX( 13 ), PY( 13 ) );
		Triangle( PX( 3 ), PY( 3 ), PX( 11 ), PY( 13 ), 1 );
		break;
	case ICON_PLUS:
		Rect( PX( 7 ), PY( 2 ), PX( 9 ), PY( 14 ) );
		Rect( PX( 2 ), PY( 7 ), PX( 14 ), PY( 9 ) );
		break;
	case ICON_GEAR:
		Arc( PX( 8 ), PY( 8 ), 3.5f * s, 0, 360 );
		for ( int i = 0; i < 8; ++i )
		{
			float a = i * 0.785398f;
			Stroke( PX( 8 + cosf( a ) * 4.5f ), PY( 8 + sinf( a ) * 4.5f ), PX( 8 + cosf( a ) * 7 ), PY( 8 + sinf( a ) * 7 ) );
		}
		break;
	case ICON_CLIPS:
		surface()->DrawOutlinedRect( x + (int)( 1 * s ), y + (int)( 2 * s ), x + (int)( 15 * s ), y + (int)( 14 * s ) );
		for ( int i = 0; i < 4; ++i )
		{
			Rect( PX( 3 + i * 3 ), PY( 3.5f ), PX( 4.5f + i * 3 ), PY( 5 ) );
			Rect( PX( 3 + i * 3 ), PY( 11 ), PX( 4.5f + i * 3 ), PY( 12.5f ) );
		}
		Rect( PX( 3 ), PY( 6.5f ), PX( 13 ), PY( 9.5f ) );
		break;
	case ICON_MOTION:
		Rect( PX( 5 ), PY( 3 ), PX( 11 ), PY( 13 ) );
		Triangle( PX( 0 ), PY( 3 ), PX( 5 ), PY( 13 ), -1 );
		Triangle( PX( 11 ), PY( 3 ), PX( 16 ), PY( 13 ), 1 );
		break;
	case ICON_GRAPH:
		Stroke( PX( 0 ), PY( 9 ), PX( 4 ), PY( 9 ) );
		Stroke( PX( 4 ), PY( 9 ), PX( 7 ), PY( 2 ) );
		Stroke( PX( 7 ), PY( 2 ), PX( 10 ), PY( 13 ) );
		Stroke( PX( 10 ), PY( 13 ), PX( 12 ), PY( 8 ) );
		Stroke( PX( 12 ), PY( 8 ), PX( 16 ), PY( 8 ) );
		break;
	case ICON_SNAP:
		Arc( PX( 8 ), PY( 7 ), 5 * s, 180, 360 );
		Rect( PX( 2.5f ), PY( 7 ), PX( 4.5f ), PY( 13 ) );
		Rect( PX( 12 ), PY( 7 ), PX( 14 ), PY( 13 ) );
		break;
	case ICON_LINEAR:
		Stroke( PX( 2 ), PY( 13 ), PX( 14 ), PY( 3 ) );
		break;
	case ICON_SPLINE:
		{
			float px = 2, py = 13;
			for ( int i = 1; i <= 12; ++i )
			{
				float f = i / 12.0f, nx = 2 + 12 * f, ny = 13 - 10 * f * f * ( 3 - 2 * f );
				Stroke( PX( px ), PY( py ), PX( nx ), PY( ny ) );
				px = nx;
				py = ny;
			}
		}
		break;
	case ICON_STEP:
		Rect( PX( 2 ), PY( 11 ), PX( 9 ), PY( 13 ) );
		Rect( PX( 7 ), PY( 3 ), PX( 9 ), PY( 13 ) );
		Rect( PX( 7 ), PY( 3 ), PX( 14 ), PY( 5 ) );
		break;
	case ICON_KEY:
		Triangle( PX( 3 ), PY( 3 ), PX( 13 ), PY( 8 ), -2 );
		Triangle( PX( 3 ), PY( 8 ), PX( 13 ), PY( 13 ), 2 );
		break;
	case ICON_FRAME_ALL:
		Rect( PX( 1 ), PY( 3 ), PX( 2.5f ), PY( 13 ) );
		Rect( PX( 13.5f ), PY( 3 ), PX( 15 ), PY( 13 ) );
		Rect( PX( 5 ), PY( 7 ), PX( 11 ), PY( 9 ) );
		Triangle( PX( 3 ), PY( 5 ), PX( 6 ), PY( 11 ), -1 );
		Triangle( PX( 10 ), PY( 5 ), PX( 13 ), PY( 11 ), 1 );
		break;
	case ICON_EYE:
		Arc( PX( 8 ), PY( 13 ), 8 * s, 215, 325 );
		Arc( PX( 8 ), PY( 3 ), 8 * s, 35, 145 );
		Rect( PX( 6 ), PY( 6 ), PX( 10 ), PY( 10 ) );
		break;
	case ICON_BLADE:
		Rect( PX( 7 ), PY( 1 ), PX( 9 ), PY( 15 ) );
		surface()->DrawOutlinedRect( x + (int)( 1 * s ), y + (int)( 5 * s ), x + (int)( 6 * s ), y + (int)( 11 * s ) );
		surface()->DrawOutlinedRect( x + (int)( 10 * s ), y + (int)( 5 * s ), x + (int)( 15 * s ), y + (int)( 11 * s ) );
		break;
	default:
		break;
	}
	#undef PX
	#undef PY
}

CSFMButton::CSFMButton( Panel *pParent, SFMIcon_t icon, const char *pszText, const char *pszCommand, const char *pszTooltip )
	: BaseClass( pParent, pszCommand, pszText, pParent, pszCommand ), m_Icon( icon ), m_bOn( false )
{
	SetContentAlignment( Label::a_center );
	SetPaintBorderEnabled( false );
	if ( pszTooltip )
	{
		GetTooltip()->SetText( pszTooltip );
		GetTooltip()->SetTooltipDelay( 500 );
	}
}

void CSFMButton::ApplySchemeSettings( IScheme *pScheme )
{
	BaseClass::ApplySchemeSettings( pScheme );
	SetPaintBorderEnabled( false );
}

void CSFMButton::PaintBackground()
{
	int w, h;
	GetSize( w, h );
	Color c = m_bOn ? SFM_COLOR_SELECT : ( IsArmed() && IsEnabled() ? Color( 82, 82, 82, 255 ) : Color( 58, 58, 58, 255 ) );
	SFM_DrawFrame( 0, 0, w, h, c, SFM_COLOR_EDGE );
}

void CSFMButton::Paint()
{
	if ( m_Icon == ICON_NONE )
	{
		BaseClass::Paint();
		return;
	}
	int w, h;
	GetSize( w, h );
	int s = MIN( MIN( w, h ) - 6, 16 );
	Color c = !IsEnabled() ? Color( 90, 90, 90, 255 ) : ( m_bOn || IsArmed() ? Color( 240, 240, 240, 255 ) : SFM_COLOR_TEXT );
	SFM_DrawIcon( m_Icon, ( w - s ) / 2, ( h - s ) / 2, s, c );
}

//-----------------------------------------------------------------------------
// Console window
//-----------------------------------------------------------------------------
class CSFMConsolePage : public CSFMPage
{
	DECLARE_CLASS_SIMPLE( CSFMConsolePage, CSFMPage );
public:
	CSFMConsolePage() : BaseClass( "Console", "Console" ) { m_pConsole = new CConsolePanel( this, "ConsolePage", false ); }
	virtual void PerformLayout()
	{
		BaseClass::PerformLayout();
		m_pConsole->SetBounds( 4, 4, GetWide() - 8, GetTall() - 8 );
	}
private:
	CConsolePanel *m_pConsole;
};
CSFMPage *SFM_CreateConsole() { return new CSFMConsolePage; }

//-----------------------------------------------------------------------------
// A place for windows. Several share it as tabs, and tabs can be dragged to other docks.
//-----------------------------------------------------------------------------
class CSFMDock : public Panel
{
	DECLARE_CLASS_SIMPLE( CSFMDock, Panel );
public:
	enum { TAB_HEIGHT = 26 };

	CSFMDock( Panel *pParent, const char *pszName ) : BaseClass( pParent, pszName ), m_nActive( 0 ), m_nDrag( -1 ), m_bDragging( false ), m_hFont( INVALID_FONT )
	{
		SetPaintBackgroundEnabled( false );
	}

	void Add( CSFMPage *pPage, bool bShow = true )
	{
		pPage->SetParent( this );
		pPage->SetVisible( false );
		m_Pages.AddToTail( pPage );
		if ( bShow )
			m_nActive = m_Pages.Count() - 1;
		InvalidateLayout();
	}
	void Remove( CSFMPage *pPage )
	{
		if ( m_Pages.FindAndRemove( pPage ) )
		{
			pPage->OnPageHidden();
			pPage->SetVisible( false );
			m_nActive = clamp( m_nActive, 0, MAX( m_Pages.Count() - 1, 0 ) );
			InvalidateLayout();
		}
	}
	bool Has( CSFMPage *pPage ) const	{ return m_Pages.Find( pPage ) != m_Pages.InvalidIndex(); }
	bool Empty() const					{ return m_Pages.Count() == 0; }
	CSFMPage *Active()					{ return m_Pages.Count() ? m_Pages[ m_nActive ] : NULL; }
	void Show( CSFMPage *pPage )
	{
		int i = m_Pages.Find( pPage );
		if ( i != m_Pages.InvalidIndex() )
			m_nActive = i;
		InvalidateLayout();
	}

	virtual void ApplySchemeSettings( IScheme *pScheme )
	{
		BaseClass::ApplySchemeSettings( pScheme );
		m_hFont = pScheme->GetFont( "Default", false );
	}

	virtual void PerformLayout()
	{
		BaseClass::PerformLayout();
		FOR_EACH_VEC( m_Pages, i )
		{
			bool bShow = i == m_nActive;
			if ( !bShow && m_Pages[i]->IsVisible() )
				m_Pages[i]->OnPageHidden();
			if ( bShow && !m_Pages[i]->IsVisible() )
				m_Pages[i]->MakeReadyForUse();		// fonts and colors, before it is painted the first time
			m_Pages[i]->SetVisible( bShow );
			m_Pages[i]->SetBounds( 1, TAB_HEIGHT, GetWide() - 2, GetTall() - TAB_HEIGHT - 1 );
		}
	}

	virtual void Paint()
	{
		int w, h;
		GetSize( w, h );
		surface()->DrawSetColor( SFM_COLOR_WINDOW );
		surface()->DrawFilledRect( 0, 0, w, TAB_HEIGHT );
		surface()->DrawSetColor( SFM_COLOR_EDGE );
		surface()->DrawOutlinedRect( 0, TAB_HEIGHT - 1, w, h );
		int x = 6;
		FOR_EACH_VEC( m_Pages, i )
		{
			int tw = TabWidth( i );
			surface()->DrawSetColor( i == m_nActive ? SFM_COLOR_PANEL : Color( 32, 32, 32, 255 ) );
			surface()->DrawFilledRect( x, 3, x + tw, TAB_HEIGHT );
			if ( i == m_nActive )
			{
				surface()->DrawSetColor( Color( 90, 116, 150, 255 ) );
				surface()->DrawFilledRect( x, 3, x + tw, 5 );
			}
			SFM_DrawText( m_hFont, x + tw / 2, 8, i == m_nActive ? Color( 235, 235, 235, 255 ) : SFM_COLOR_DIM, 0, m_Pages[i]->Title() );
			x += tw + 2;
		}
		if ( m_Pages.Count() )
			SFM_DrawText( m_hFont, w - 10, 7, SFM_COLOR_DIM, 0, "x" );
	}

	virtual void OnMousePressed( MouseCode code );
	virtual void OnMouseReleased( MouseCode code );
	virtual void OnCursorMoved( int x, int y );

private:
	int TabWidth( int i ) { return SFM_TextWidth( m_hFont, m_Pages[i]->Title() ) + 28; }
	int TabAt( int mx )
	{
		int x = 6;
		FOR_EACH_VEC( m_Pages, i )
		{
			int tw = TabWidth( i );
			if ( mx >= x && mx < x + tw )
				return i;
			x += tw + 2;
		}
		return -1;
	}

	CUtlVector<CSFMPage *>	m_Pages;
	int						m_nActive, m_nDrag, m_nDragX, m_nDragY;
	bool					m_bDragging;
	HFont					m_hFont;
};

//-----------------------------------------------------------------------------
// The workspace
//-----------------------------------------------------------------------------
enum { PAGE_VIEWPORT1, PAGE_VIEWPORT2, PAGE_ANIMSETS, PAGE_ELEMENTS, PAGE_TIMELINE, PAGE_CONSOLE, NUM_PAGES };
enum { DOCK_LEFT, DOCK_LEFT_BOTTOM, DOCK_MAIN, DOCK_MAIN_RIGHT, DOCK_BOTTOM, NUM_DOCKS };
enum { SPLIT_LEFT, SPLIT_LEFT_ROW, SPLIT_ROW, SPLIT_MAIN, NUM_SPLITS };

class CSFMWorkspace : public EditablePanel
{
	DECLARE_CLASS_SIMPLE( CSFMWorkspace, EditablePanel );
public:
	enum { MENU_HEIGHT = 26, STATUS_HEIGHT = 20, GAP = 4 };

	CSFMWorkspace( VPANEL parent );

	virtual void ApplySchemeSettings( IScheme *pScheme )
	{
		BaseClass::ApplySchemeSettings( pScheme );
		m_hFont = pScheme->GetFont( "Default", false );
		SetBgColor( SFM_COLOR_WINDOW );
	}
	virtual void PerformLayout();
	virtual void OnThink();
	virtual void PaintBackground();
	virtual void Paint();
	virtual void OnMousePressed( MouseCode code );
	virtual void OnMouseReleased( MouseCode code );
	virtual void OnCursorMoved( int x, int y );
	virtual void OnMouseCaptureLost()	{ m_nDragSplit = -1; }
	virtual void OnKeyCodeTyped( KeyCode code );
	virtual void OnScreenSizeChanged( int, int ) { InvalidateLayout(); }

	void Command( const char *pszCommand );
	virtual void OnCommand( const char *pszCommand ) { Command( pszCommand ); }

	CSFMDock *DockAt( int x, int y );
	void ClosePage( CSFMPage *pPage );
	void ShowPage( int nPage );
	void Layout( bool bSideBySide );

	MESSAGE_FUNC_CHARPTR( OnFileSelected, "FileSelected", fullpath )
	{
		if ( !m_szImportTo.empty() )
		{
			const std::vector<sfm::AnimSet> &sets = SFMEd()->AnimSets();
			for ( size_t i = 0; i < sets.size(); ++i )
			{
				if ( sets[i].name == m_szImportTo && sets[i].target )
				{
					SFM()->ImportAnimation( sets[i].target, fullpath );
					break;
				}
			}
			m_szImportTo.clear();
			return;
		}
		if ( m_bOpening )
			SFM()->Open( fullpath );
		else if ( SFM()->Save( fullpath ) && m_szAfterSave[0] )
			engine->ClientCmd_Unrestricted( "quit\n" );
		m_szAfterSave[0] = '\0';
	}
	MESSAGE_FUNC( OnConfirmedNew, "ConfirmedNew" )		{ SFM_OpenDialog( DIALOG_NEW_SESSION ); }
	MESSAGE_FUNC( OnConfirmedOpen, "ConfirmedOpen" )	{ FileDialog( true ); }
	MESSAGE_FUNC( OnConfirmedQuit, "ConfirmedQuit" )	{ engine->ClientCmd_Unrestricted( "quit\n" ); }

private:
	void KeepOnTop();
	bool ConfirmDiscard( const char *pszMessage );
	void FileDialog( bool bOpen );
	int  SplitAt( int x, int y );
	void SplitRect( int nSplit, int &x0, int &y0, int &x1, int &y1 );
	void BuildMenus();

	MenuBar		*m_pMenuBar;
	CSFMDock	*m_pDocks[ NUM_DOCKS ];
	CSFMPage	*m_pPages[ NUM_PAGES ];
	float		m_flSplits[ NUM_SPLITS ];
	int			m_nDragSplit;
	HFont		m_hFont;
	bool		m_bOpening;
	std::string	m_szImportTo;		// the file dialog is open for an animation for this
	char		m_szAfterSave[16];
	float		m_flFrameTime;
};

// For sfm_window.cpp, which can't include any of this
void SFM_EngineCommand( const char *pszCommand )	{ engine->ClientCmd_Unrestricted( pszCommand ); }
void SFM_PictureSize( int &w, int &h )				{ engine->GetScreenSize( w, h ); }
bool SFM_MayResize()								{ return !SFM()->IsRendering(); }

static CSFMWorkspace *s_pWorkspace;
Panel *SFM_Workspace() { return s_pWorkspace; }
void SFM_Command( const char *pszCommand )
{
	if ( s_pWorkspace )
		s_pWorkspace->Command( pszCommand );
}

void SFM_ShowMenu( Menu *pMenu )
{
	pMenu->SetScheme( s_pWorkspace->GetScheme() );
	pMenu->SetParent( s_pWorkspace );
	pMenu->MakeReadyForUse();
	pMenu->InvalidateLayout( true, true );		// it needs its size to stay on the screen
	Menu::PlaceContextMenu( s_pWorkspace, pMenu );
}

void CSFMDock::OnMousePressed( MouseCode code )
{
	int x, y;
	input()->GetCursorPos( x, y );
	ScreenToLocal( x, y );
	if ( y >= TAB_HEIGHT )
		return;
	if ( x > GetWide() - 20 && Active() )
	{
		s_pWorkspace->ClosePage( Active() );
		return;
	}
	m_nDrag = TabAt( x );
	if ( m_nDrag >= 0 )
	{
		m_nActive = m_nDrag;
		m_nDragX = x;
		m_nDragY = y;
		m_bDragging = false;
		InvalidateLayout();
		input()->SetMouseCapture( GetVPanel() );
	}
}

void CSFMDock::OnCursorMoved( int x, int y )
{
	if ( m_nDrag >= 0 && abs( x - m_nDragX ) + abs( y - m_nDragY ) > 12 )
		m_bDragging = true;
	SetCursor( m_bDragging ? dc_sizeall : dc_arrow );
}

void CSFMDock::OnMouseReleased( MouseCode code )
{
	if ( m_nDrag < 0 )
		return;
	input()->SetMouseCapture( NULL );
	CSFMPage *pPage = m_Pages[ m_nDrag ];
	m_nDrag = -1;
	SetCursor( dc_arrow );
	if ( !m_bDragging )
		return;
	m_bDragging = false;
	int x, y;
	input()->GetCursorPos( x, y );
	CSFMDock *pTo = s_pWorkspace->DockAt( x, y );
	if ( pTo && pTo != this )
	{
		Remove( pPage );
		pTo->Add( pPage );
		s_pWorkspace->InvalidateLayout();
	}
}

CSFMWorkspace::CSFMWorkspace( VPANEL parent ) : BaseClass( NULL, "SFMWorkspace" ), m_nDragSplit( -1 ), m_hFont( INVALID_FONT ), m_bOpening( false ), m_flFrameTime( 0 )
{
	s_pWorkspace = this;
	m_szAfterSave[0] = '\0';
	SetParent( parent );
	SetScheme( scheme()->LoadSchemeFromFileEx( parent, "resource/SFMScheme.res", "SFMScheme" ) );
	SetProportional( false );
	SetPaintBackgroundEnabled( true );
	SetKeyBoardInputEnabled( true );
	SetMouseInputEnabled( true );
	MakePopup( false );
	SetVisible( true );
	SetSize( 640, 480 );

	for ( int i = 0; i < NUM_DOCKS; ++i )
		m_pDocks[i] = new CSFMDock( this, "Dock" );
	m_pPages[ PAGE_VIEWPORT1 ] = SFM_CreateViewport( 0 );
	m_pPages[ PAGE_VIEWPORT2 ] = SFM_CreateViewport( 1 );
	m_pPages[ PAGE_ANIMSETS ] = SFM_CreateAnimSetEditor();
	m_pPages[ PAGE_ELEMENTS ] = SFM_CreateElementViewer();
	m_pPages[ PAGE_TIMELINE ] = SFM_CreateTimeline();
	m_pPages[ PAGE_CONSOLE ] = SFM_CreateConsole();
	Layout( false );
	BuildMenus();
}

void CSFMWorkspace::Layout( bool bSideBySide )
{
	for ( int d = 0; d < NUM_DOCKS; ++d )
	{
		for ( int p = 0; p < NUM_PAGES; ++p )
			m_pDocks[d]->Remove( m_pPages[p] );
	}
	m_pDocks[ DOCK_LEFT ]->Add( m_pPages[ PAGE_ANIMSETS ] );
	m_pDocks[ DOCK_LEFT ]->Add( m_pPages[ PAGE_ELEMENTS ], false );
	m_pDocks[ DOCK_MAIN ]->Add( m_pPages[ PAGE_VIEWPORT1 ] );
	m_pDocks[ bSideBySide ? DOCK_MAIN_RIGHT : DOCK_LEFT_BOTTOM ]->Add( m_pPages[ PAGE_VIEWPORT2 ] );
	m_pDocks[ DOCK_BOTTOM ]->Add( m_pPages[ PAGE_TIMELINE ] );
	m_pDocks[ DOCK_BOTTOM ]->Add( m_pPages[ PAGE_CONSOLE ], false );
	m_flSplits[ SPLIT_LEFT ] = 0.24f;
	m_flSplits[ SPLIT_LEFT_ROW ] = 0.64f;
	m_flSplits[ SPLIT_ROW ] = bSideBySide ? 0.54f : 0.74f;
	m_flSplits[ SPLIT_MAIN ] = 0.5f;
	InvalidateLayout();
}

void CSFMWorkspace::BuildMenus()
{
	m_pMenuBar = new MenuBar( this, "MenuBar" );
	static const struct { const char *menu, *text, *command; } items[] =
	{
		{ "  File  ", "New session...", "new" },
		{ NULL, "Open session...", "open" },
		{ NULL, NULL, NULL },
		{ NULL, "Save                         Ctrl+S", "save" },
		{ NULL, "Save as...", "saveas" },
		{ NULL, NULL, NULL },
		{ NULL, "Export images...", "render" },
		{ NULL, NULL, NULL },
		{ NULL, "Exit", "exit" },
		{ "  Edit  ", "Undo                         Ctrl+Z", "undo" },
		{ NULL, "Redo                         Ctrl+Y", "redo" },
		{ NULL, NULL, NULL },
		{ NULL, "Add model...", "addmodel" },
		{ NULL, "Add camera", "addcamera" },
		{ NULL, "Add light", "addlight" },
		{ NULL, "Delete selected object    Del", "delete" },
		{ NULL, NULL, NULL },
		{ NULL, "Add shot", "addshot" },
		{ NULL, "Split shot at playhead     B", "split" },
		{ NULL, "Delete shot", "deleteshot" },
		{ NULL, NULL, NULL },
		{ NULL, "Add key for selection       M", "key" },
		{ "  Windows  ", "Primary Viewport", "window 0" },
		{ NULL, "Secondary Viewport", "window 1" },
		{ NULL, "Animation Set Editor", "window 2" },
		{ NULL, "Element Viewer", "window 3" },
		{ NULL, "Timeline", "window 4" },
		{ NULL, "Console", "window 5" },
		{ NULL, NULL, NULL },
		{ NULL, "Layout: large viewport", "layout large" },
		{ NULL, "Layout: side by side", "layout side" },
		{ "  View  ", "Clip editor                    F2", "mode clip" },
		{ NULL, "Motion editor                 F3", "mode motion" },
		{ NULL, "Graph editor                  F4", "mode graph" },
		{ NULL, NULL, NULL },
		{ NULL, "Show bones", "bones" },
		{ NULL, "Snap to frames", "snap" },
		{ NULL, "24 frames per second", "fps 24" },
		{ NULL, "30 frames per second", "fps 30" },
		{ NULL, "60 frames per second", "fps 60" },
		{ "  Help  ", "Controls", "help" },
	};
	Menu *pMenu = NULL;
	for ( int i = 0; i < ARRAYSIZE( items ); ++i )
	{
		if ( items[i].menu )
		{
			pMenu = new Menu( this, "Menu" );
			m_pMenuBar->AddMenu( items[i].menu, pMenu );
		}
		if ( items[i].text )
			pMenu->AddMenuItem( items[i].text, new KeyValues( "Command", "command", items[i].command ), this );
		else
			pMenu->AddSeparator();
	}
}

void CSFMWorkspace::PerformLayout()
{
	BaseClass::PerformLayout();
	int w, h;
	surface()->GetScreenSize( w, h );
	SetBounds( 0, 0, w, h );
	m_pMenuBar->SetBounds( 0, 0, w, MENU_HEIGHT );

	int top = MENU_HEIGHT, bottom = h - STATUS_HEIGHT;
	bool bLeft = !m_pDocks[ DOCK_LEFT ]->Empty() || !m_pDocks[ DOCK_LEFT_BOTTOM ]->Empty();
	int xLeft = bLeft ? (int)( w * m_flSplits[ SPLIT_LEFT ] ) : 0;
	bool bBoth = !m_pDocks[ DOCK_LEFT ]->Empty() && !m_pDocks[ DOCK_LEFT_BOTTOM ]->Empty();
	int yLeft = bBoth ? top + (int)( ( bottom - top ) * m_flSplits[ SPLIT_LEFT_ROW ] ) : ( m_pDocks[ DOCK_LEFT ]->Empty() ? top : bottom );
	m_pDocks[ DOCK_LEFT ]->SetVisible( bLeft && !m_pDocks[ DOCK_LEFT ]->Empty() );
	m_pDocks[ DOCK_LEFT ]->SetBounds( 2, top, xLeft - 2, yLeft - top );
	m_pDocks[ DOCK_LEFT_BOTTOM ]->SetVisible( bLeft && !m_pDocks[ DOCK_LEFT_BOTTOM ]->Empty() );
	m_pDocks[ DOCK_LEFT_BOTTOM ]->SetBounds( 2, yLeft + ( bBoth ? GAP : 0 ), xLeft - 2, bottom - yLeft - ( bBoth ? GAP : 0 ) );

	int x = bLeft ? xLeft + GAP : 2, right = w - 2;
	bool bMain = !m_pDocks[ DOCK_MAIN ]->Empty(), bMainRight = !m_pDocks[ DOCK_MAIN_RIGHT ]->Empty(), bBottom = !m_pDocks[ DOCK_BOTTOM ]->Empty();
	int yRow = bBottom ? ( bMain || bMainRight ? top + (int)( ( bottom - top ) * m_flSplits[ SPLIT_ROW ] ) : top ) : bottom;
	int xMid = bMain && bMainRight ? x + (int)( ( right - x ) * m_flSplits[ SPLIT_MAIN ] ) : ( bMain ? right : x );
	m_pDocks[ DOCK_MAIN ]->SetVisible( bMain );
	m_pDocks[ DOCK_MAIN ]->SetBounds( x, top, xMid - x, yRow - top );
	int xSecond = xMid + ( bMain && bMainRight ? GAP : 0 );
	m_pDocks[ DOCK_MAIN_RIGHT ]->SetVisible( bMainRight );
	m_pDocks[ DOCK_MAIN_RIGHT ]->SetBounds( xSecond, top, right - xSecond, yRow - top );
	int yBottom = yRow + ( bMain || bMainRight ? GAP : 0 );
	m_pDocks[ DOCK_BOTTOM ]->SetVisible( bBottom );
	m_pDocks[ DOCK_BOTTOM ]->SetBounds( x, yBottom, right - x, bottom - yBottom );
	for ( int i = 0; i < NUM_DOCKS; ++i )
		m_pDocks[i]->InvalidateLayout();
}

void CSFMWorkspace::SplitRect( int n, int &x0, int &y0, int &x1, int &y1 )
{
	int lx, ly, lw, lh, mx, my, mw, mh;
	m_pDocks[ DOCK_LEFT ]->GetBounds( lx, ly, lw, lh );
	m_pDocks[ DOCK_MAIN ]->GetBounds( mx, my, mw, mh );
	int w = GetWide(), h = GetTall() - STATUS_HEIGHT;
	x0 = y0 = x1 = y1 = 0;
	switch ( n )
	{
	case SPLIT_LEFT:		x0 = lx + lw; x1 = x0 + GAP; y0 = MENU_HEIGHT; y1 = h; break;
	case SPLIT_LEFT_ROW:	x0 = lx; x1 = lx + lw; y0 = ly + lh; y1 = y0 + GAP; break;
	case SPLIT_ROW:			x0 = mx; x1 = w; y0 = my + mh; y1 = y0 + GAP; break;
	case SPLIT_MAIN:		x0 = mx + mw; x1 = x0 + GAP; y0 = my; y1 = my + mh; break;
	}
}

int CSFMWorkspace::SplitAt( int x, int y )
{
	static const int order[] = { SPLIT_LEFT_ROW, SPLIT_MAIN, SPLIT_ROW, SPLIT_LEFT };
	for ( int i = 0; i < NUM_SPLITS; ++i )
	{
		int x0, y0, x1, y1;
		SplitRect( order[i], x0, y0, x1, y1 );
		if ( x >= x0 && x < x1 && y >= y0 && y < y1 )
			return order[i];
	}
	return -1;
}

void CSFMWorkspace::OnMousePressed( MouseCode code )
{
	RequestFocus();
	int x, y;
	input()->GetCursorPos( x, y );
	ScreenToLocal( x, y );
	m_nDragSplit = code == MOUSE_LEFT ? SplitAt( x, y ) : -1;
	if ( m_nDragSplit >= 0 )
		input()->SetMouseCapture( GetVPanel() );
}

void CSFMWorkspace::OnMouseReleased( MouseCode code )
{
	if ( m_nDragSplit >= 0 )
		input()->SetMouseCapture( NULL );
	m_nDragSplit = -1;
}

void CSFMWorkspace::OnCursorMoved( int x, int y )
{
	int n = m_nDragSplit >= 0 ? m_nDragSplit : SplitAt( x, y );
	SetCursor( n < 0 ? dc_arrow : ( n == SPLIT_LEFT || n == SPLIT_MAIN ? dc_sizewe : dc_sizens ) );
	if ( m_nDragSplit < 0 )
		return;
	int mx, my, mw, mh;
	m_pDocks[ DOCK_MAIN ]->GetBounds( mx, my, mw, mh );
	float top = MENU_HEIGHT, tall = GetTall() - STATUS_HEIGHT - MENU_HEIGHT;
	float f = 0.5f;
	switch ( n )
	{
	case SPLIT_LEFT:		f = (float)x / GetWide(); break;
	case SPLIT_LEFT_ROW:
	case SPLIT_ROW:			f = ( y - top ) / tall; break;
	case SPLIT_MAIN:		f = (float)( x - mx ) / MAX( GetWide() - mx, 1 ); break;
	}
	m_flSplits[ n ] = clamp( f, 0.08f, 0.92f );
	InvalidateLayout();
}

CSFMDock *CSFMWorkspace::DockAt( int x, int y )
{
	for ( int i = 0; i < NUM_DOCKS; ++i )
	{
		if ( m_pDocks[i]->IsVisible() && m_pDocks[i]->IsWithin( x, y ) )
			return m_pDocks[i];
	}
	return NULL;
}

void CSFMWorkspace::ClosePage( CSFMPage *pPage )
{
	for ( int i = 0; i < NUM_DOCKS; ++i )
		m_pDocks[i]->Remove( pPage );
	InvalidateLayout();
}

void CSFMWorkspace::ShowPage( int nPage )
{
	static const int home[ NUM_PAGES ] = { DOCK_MAIN, DOCK_LEFT_BOTTOM, DOCK_LEFT, DOCK_LEFT, DOCK_BOTTOM, DOCK_BOTTOM };
	for ( int i = 0; i < NUM_DOCKS; ++i )
	{
		if ( m_pDocks[i]->Has( m_pPages[ nPage ] ) )
		{
			m_pDocks[i]->Show( m_pPages[ nPage ] );
			return;
		}
	}
	m_pDocks[ home[ nPage ] ]->Add( m_pPages[ nPage ] );
	InvalidateLayout();
}

//-----------------------------------------------------------------------------
// The game UI brings its background to the front now and then, and it can't be told not to.
//-----------------------------------------------------------------------------
void CSFMWorkspace::KeepOnTop()
{
	VPANEL self = GetVPanel(), other[2] = { enginevgui->GetPanel( PANEL_GAMEUIDLL ), enginevgui->GetPanel( PANEL_CLIENTDLL ) };
	CUtlVector<VPANEL> ours;		// dialogs and menus of the workspace have to stay above it
	bool bAbove = false, bCovered = false;
	for ( int i = 0; i < surface()->GetPopupCount(); ++i )
	{
		VPANEL popup = surface()->GetPopup( i );
		if ( popup == self )
			bAbove = true;
		else if ( popup && ipanel()->HasParent( popup, self ) )
			ours.AddToTail( popup );
		else if ( popup && bAbove && ipanel()->IsVisible( popup ) && ( ipanel()->HasParent( popup, other[0] ) || ipanel()->HasParent( popup, other[1] ) ) )
			bCovered = true;
	}
	if ( !bCovered )
		return;
	surface()->MovePopupToFront( self );
	FOR_EACH_VEC( ours, i )
	{
		surface()->MovePopupToFront( ours[i] );
	}
	if ( !input()->GetFocus() || !ipanel()->HasParent( input()->GetFocus(), self ) )
		RequestFocus();
}

void CSFMWorkspace::OnThink()
{
	BaseClass::OnThink();
	KeepOnTop();
	SFM_UpdateWindow();
	int w, h;
	surface()->GetScreenSize( w, h );
	if ( w != GetWide() || h != GetTall() )
		InvalidateLayout();

	// Shortcuts have to work no matter what was clicked last, also after a menu or dialog is gone
	VPANEL focus = input()->GetFocus();
	if ( !input()->GetAppModalSurface() && ( !focus || ( focus != GetVPanel() && !ipanel()->HasParent( focus, GetVPanel() ) ) || !ipanel()->IsFullyVisible( focus ) ) )
		RequestFocus();

	// This root is shown both at the menu and in a map, on top of either
	VPANEL wanted = enginevgui->GetPanel( PANEL_TOOLS );
	if ( ipanel()->GetParent( GetVPanel() ) != wanted )
	{
		SetParent( wanted );
		SetKeyBoardInputEnabled( true );
		SetMouseInputEnabled( true );
		SetZPos( 0 );
	}
	bool bRender = SFM()->IsRendering();
	for ( int i = 0; i < NUM_DOCKS; ++i )
	{
		if ( bRender && m_pDocks[i]->IsVisible() )
			m_pDocks[i]->SetVisible( false );
	}
	if ( m_pMenuBar->IsVisible() == bRender )
	{
		m_pMenuBar->SetVisible( !bRender );
		InvalidateLayout();
	}
	m_flFrameTime = m_flFrameTime * 0.95f + gpGlobals->absoluteframetime * 0.05f;
}

void CSFMWorkspace::PaintBackground()
{
	// Everything but the docks; those paint themselves, and leave the picture in a viewport alone
	int w, h;
	GetSize( w, h );
	surface()->DrawSetColor( SFM_COLOR_WINDOW );
	if ( SFM()->IsRendering() )
	{
		surface()->DrawFilledRect( 0, h - 60, w, h );
		return;
	}
	surface()->DrawFilledRect( 0, 0, w, MENU_HEIGHT );
	surface()->DrawFilledRect( 0, h - STATUS_HEIGHT, w, h );
	surface()->DrawFilledRect( 0, 0, 2, h );
	surface()->DrawFilledRect( w - 2, 0, w, h );
	for ( int i = 0; i < NUM_SPLITS; ++i )
	{
		int x0, y0, x1, y1;
		SplitRect( i, x0, y0, x1, y1 );
		surface()->DrawFilledRect( x0, y0, x1, y1 );
	}
	bool bAny = false;
	for ( int i = 0; i < NUM_DOCKS; ++i )
		bAny = bAny || m_pDocks[i]->IsVisible();
	if ( !bAny )
		surface()->DrawFilledRect( 0, 0, w, h );
}

void CSFMWorkspace::Paint()
{
	int w, h;
	GetSize( w, h );
	if ( SFM()->IsRendering() )
	{
		SFM_DrawText( m_hFont, w / 2, h - 44, SFM_COLOR_TEXT, 0, SFM()->Status() );
		SFM_DrawText( m_hFont, w / 2, h - 26, SFM_COLOR_DIM, 0, "Esc stops" );
		return;
	}
	SFM_DrawText( m_hFont, 8, h - STATUS_HEIGHT + 3, SFM_COLOR_DIM, 1, SFM()->Status() );

	char sz[256];
	V_sprintf_safe( sz, "Mem: %.0f MB   |   %.1f fps   |   Film: %g fps", SFM_MemoryUsedMB(), m_flFrameTime > 0 ? 1.0f / m_flFrameTime : 0.0f, SFMEd()->fps );
	SFM_DrawText( m_hFont, w - 10, h - STATUS_HEIGHT + 3, SFM_COLOR_DIM, -1, sz );
}

void CSFMWorkspace::OnKeyCodeTyped( KeyCode code )
{
	bool bCtrl = input()->IsKeyDown( KEY_LCONTROL ) || input()->IsKeyDown( KEY_RCONTROL );
	bool bShift = input()->IsKeyDown( KEY_LSHIFT ) || input()->IsKeyDown( KEY_RSHIFT );
	switch ( code )
	{
	case KEY_ESCAPE:	if ( SFM()->IsRendering() ) SFM()->StopRender(); return;
	case KEY_SPACE:		Command( "play" ); return;
	case KEY_LEFT:		Command( bShift ? "shotfirst" : "frameback" ); return;
	case KEY_RIGHT:		Command( bShift ? "shotlast" : "framenext" ); return;
	case KEY_UP:		Command( "shotfirst" ); return;
	case KEY_DOWN:		Command( "shotlast" ); return;
	case KEY_M:			if ( !bCtrl ) Command( "key" ); return;
	case KEY_HOME:		SFM()->SetTime( 0 ); return;
	case KEY_END:		SFM()->SetTime( SFM()->GetSession().Duration() ); return;
	case KEY_F2:		Command( "mode clip" ); return;
	case KEY_F3:		Command( "mode motion" ); return;
	case KEY_F4:		Command( "mode graph" ); return;
	case KEY_DELETE:	Command( "delete" ); return;
	case KEY_Q:			if ( !bCtrl ) SFMEd()->tool = TOOL_SELECT; return;
	case KEY_T:			if ( !bCtrl ) SFMEd()->tool = TOOL_MOVE; return;
	case KEY_R:			if ( !bCtrl ) SFMEd()->tool = TOOL_ROTATE; return;
	case KEY_Z:			if ( bCtrl ) Command( bShift ? "redo" : "undo" ); return;
	case KEY_Y:			if ( bCtrl ) Command( "redo" ); return;
	case KEY_S:			if ( bCtrl ) Command( bShift ? "saveas" : "save" ); return;
	case KEY_O:			if ( bCtrl ) Command( "open" ); return;
	case KEY_N:			if ( bCtrl ) Command( "new" ); return;
	case KEY_B:
		if ( bCtrl || SFMEd()->mode == MODE_CLIP )
			Command( "split" );
		else
			SFM()->SetStatus( "B splits shots in the clip editor (F2)" );
		return;
	default:			BaseClass::OnKeyCodeTyped( code ); return;
	}
}

bool CSFMWorkspace::ConfirmDiscard( const char *pszMessage )
{
	if ( !SFM()->IsOpen() || !SFM()->IsModified() )
		return true;
	QueryBox *pBox = new QueryBox( "Unsaved changes", "The open session has changes that haven't been saved. Discard them?", this );
	pBox->AddActionSignalTarget( this );
	pBox->SetOKButtonText( "Discard" );
	pBox->SetOKCommand( new KeyValues( pszMessage ) );
	pBox->DoModal();
	return false;
}

void CSFMWorkspace::FileDialog( bool bOpen )
{
	m_bOpening = bOpen;
	m_szImportTo.clear();
	g_pFullFileSystem->CreateDirHierarchy( "elements/sessions", "DEFAULT_WRITE_PATH" );
	FileOpenDialog *pDialog = new FileOpenDialog( this, bOpen ? "Open session" : "Save session as", bOpen ? FOD_OPEN : FOD_SAVE, NULL );
	pDialog->AddFilter( "*.dmx", "Sessions (*.dmx)", true );
	char szDir[MAX_PATH];
	V_ComposeFileName( engine->GetGameDirectory(), "elements/sessions", szDir, sizeof( szDir ) );
	pDialog->SetStartDirectory( szDir );
	pDialog->AddActionSignalTarget( this );
	pDialog->DoModal( false );
}

void CSFMWorkspace::Command( const char *pszCommand )
{
	CSFMClient *p = SFM();
	CSFMEditor *pEditor = SFMEd();
	sfm::Session &s = p->GetSession();
	int nShot = pEditor->Shot();
	CCommand args;
	args.Tokenize( pszCommand );
	const char *c = args.ArgC() ? args[0] : "";
	const char *a = args.ArgC() > 1 ? args[1] : "";

	if ( !V_stricmp( c, "new" ) )
	{
		if ( ConfirmDiscard( "ConfirmedNew" ) )
			OnConfirmedNew();
	}
	else if ( !V_stricmp( c, "open" ) )
	{
		if ( ConfirmDiscard( "ConfirmedOpen" ) )
			OnConfirmedOpen();
	}
	else if ( !V_stricmp( c, "exit" ) )
	{
		if ( ConfirmDiscard( "ConfirmedQuit" ) )
			OnConfirmedQuit();
	}
	else if ( !V_stricmp( c, "save" ) )
	{
		if ( p->IsOpen() )
			*p->FileName() ? (void)p->Save( NULL ) : FileDialog( false );
	}
	else if ( !V_stricmp( c, "saveas" ) )
	{
		if ( p->IsOpen() )
			FileDialog( false );
	}
	else if ( !V_stricmp( c, "window" ) )
		ShowPage( clamp( V_atoi( a ), 0, NUM_PAGES - 1 ) );
	else if ( !V_stricmp( c, "layout" ) )
		Layout( !V_stricmp( a, "side" ) );
	else if ( !V_stricmp( c, "mode" ) )
	{
		pEditor->mode = !V_stricmp( a, "motion" ) ? MODE_MOTION : ( !V_stricmp( a, "graph" ) ? MODE_GRAPH : MODE_CLIP );
		ShowPage( PAGE_TIMELINE );
	}
	else if ( !V_stricmp( c, "bones" ) )
		pEditor->showBones = !pEditor->showBones;
	else if ( !V_stricmp( c, "snap" ) )
		pEditor->snapFrames = !pEditor->snapFrames;
	else if ( !V_stricmp( c, "fps" ) )
		pEditor->fps = clamp( V_atof( a ), 1.0f, 1000.0f );
	else if ( !V_stricmp( c, "help" ) )
	{
		QueryBox *pBox = new QueryBox( "Controls",
			"In a viewport\n"
			"   Click: select an object. Click it again: select one of its bones, or a handle of its rig\n"
			"   Right click: materials, animation, rig scripts and everything else for an object\n"
			"   Drag: look around, with W A S D to fly, Z and X for up and down, Shift for faster\n"
			"   Wheel: field of view. With Ctrl: fly speed. Middle button: move sideways\n"
			"   Q select, T move, R rotate\n\n"
			"Animation set editor\n"
			"   Eye: visible. Arrow: can be selected in a viewport. Box: locked where it is now\n"
			"   Drag a transform onto another one to lock it to that\n\n"
			"Playback\n"
			"   Space: play. Left and right: one frame. Up and down: previous and next cut\n\n"
			"Timeline\n"
			"   M sets a key at the playhead for everything selected\n"
			"   F2 clip editor: a change applies to the whole shot. B splits the shot at the playhead\n"
			"   F3 motion editor: drag to select time, a change applies to the green part\n"
			"   F4 graph editor: a change sets a key at the playhead. Del removes selected keys\n"
			"   Wheel: zoom. With Ctrl in the graph: zoom the values. F: show everything", this );
		pBox->SetCancelButtonVisible( false );
		pBox->SetOKButtonText( "Close" );
		pBox->DoModal();
	}
	else if ( !p->IsOpen() )
		p->SetStatus( "Create or open a session first" );
	else if ( !V_stricmp( c, "play" ) )
		p->Play( !p->IsPlaying() );
	else if ( !V_stricmp( c, "frameback" ) || !V_stricmp( c, "framenext" ) )
	{
		p->Play( false );
		int nFrame = RoundFloatToInt( (float)( sfm::TimeToSeconds( p->GetTime() ) * pEditor->fps ) );
		p->SetTime( sfm::SecondsToTime( ( nFrame + ( !V_stricmp( c, "framenext" ) ? 1 : -1 ) ) / pEditor->fps ) );
	}
	else if ( !V_stricmp( c, "start" ) )
		p->SetTime( 0 );
	else if ( !V_stricmp( c, "end" ) )
		p->SetTime( s.Duration() );
	else if ( !V_stricmp( c, "shotfirst" ) || !V_stricmp( c, "shotlast" ) )
	{
		bool bBack = !V_stricmp( c, "shotfirst" );
		int nNow = p->GetTime(), nTo = bBack ? 0 : s.Duration();
		for ( size_t i = 0; i < s.Shots().size(); ++i )
		{
			int t = s.Shots()[i].start;
			if ( bBack ? ( t < nNow && t > nTo ) : ( t > nNow && t < nTo ) )
				nTo = t;
		}
		p->SetTime( nTo );
	}
	else if ( !V_stricmp( c, "undo" ) || !V_stricmp( c, "redo" ) )
	{
		bool bUndo = !V_stricmp( c, "undo" );
		std::string name = bUndo ? s.UndoName() : s.RedoName();
		if ( bUndo ? s.Undo() : s.Redo() )
		{
			p->Changed();
			p->SetStatus( "%s: %s", bUndo ? "Undone" : "Redone", name.c_str() );
		}
		else
			p->SetStatus( bUndo ? "Nothing to undo" : "Nothing to redo" );
	}
	else if ( !V_stricmp( c, "addmodel" ) )
		SFM_OpenDialog( DIALOG_MODELS );
	else if ( !V_stricmp( c, "render" ) )
		SFM_OpenDialog( DIALOG_RENDER );
	else if ( !V_stricmp( c, "addshot" ) )
	{
		int nLast = (int)s.Shots().size() - 1;
		char szName[32];
		V_sprintf_safe( szName, "shot%d", nLast + 2 );
		int n = s.AddShot( szName, nLast >= 0 ? s.Shots()[ nLast ].mapName : "", 5 * sfm::TIME_UNITS_PER_SECOND );
		if ( n >= 0 )
		{
			p->Changed();
			p->SetTime( s.Shots()[n].start );
		}
	}
	else if ( nShot < 0 )
		p->SetStatus( "There is no shot at the playhead" );
	else if ( !V_stricmp( c, "split" ) )
	{
		if ( s.SplitShot( nShot, pEditor->Snap( p->GetTime() ) ) )
			p->Changed();
		else
			p->SetStatus( "Put the playhead inside a shot to split it" );
	}
	else if ( !V_stricmp( c, "deleteshot" ) )
	{
		if ( s.RemoveShot( nShot ) )
		{
			p->Changed();
			p->SetTime( MIN( p->GetTime(), s.Duration() ) );
		}
		else
			p->SetStatus( "A session needs at least one shot" );
	}
	else if ( !V_stricmp( c, "key" ) )
	{
		if ( pEditor->AddKeys() )
			ShowPage( PAGE_TIMELINE );
	}
	else if ( !V_stricmp( c, "sequences" ) )
		SFM_OpenDialog( DIALOG_SEQUENCES );
	else if ( !V_stricmp( c, "script" ) )
		p->RunScript( args.ArgC() > 1 ? pszCommand + 7 : "" );
	else if ( !V_stricmp( c, "materials" ) || !V_stricmp( c, "nomaterials" ) || !V_stricmp( c, "importanim" ) || !V_stricmp( c, "viewelement" ) ||
			  !V_stricmp( c, "detachrig" ) || !V_stricmp( c, "lookthrough" ) )
	{
		const sfm::AnimSet *pSet = pEditor->SelectedSet();
		if ( !pSet || !pSet->target )
			p->SetStatus( "Select an object first" );
		else if ( !V_stricmp( c, "materials" ) )
		{
			if ( p->AddOverrideMaterials( pSet->target ) )
				SFM_ShowElement( pSet->target );
		}
		else if ( !V_stricmp( c, "nomaterials" ) )
		{
			s.RemoveOverrideMaterials( nShot, pSet->target );
			p->Changed();
			p->SetStatus( "%s has its own materials again", pSet->name.c_str() );
		}
		else if ( !V_stricmp( c, "viewelement" ) )
			SFM_ShowElement( pSet->target );
		else if ( !V_stricmp( c, "detachrig" ) )
		{
			std::string name = pSet->name;
			s.SetBakeRate( pEditor->fps );
			s.RemoveRig( nShot, pSet->element );
			pEditor->SelectSet( pSet->element );
			p->Changed();
			p->SetStatus( "Detached the rig of %s, its movement is animation of the bones now", name.c_str() );
		}
		else if ( !V_stricmp( c, "lookthrough" ) )
		{
			pEditor->viewports[0].mode = CAMERA_OTHER;
			pEditor->viewports[0].camera = pSet->target->name;
		}
		else
		{
			FileOpenDialog *pDialog = new FileOpenDialog( this, "Import animation", FOD_OPEN, NULL );
			pDialog->AddFilter( "*.dmx;*.smd", "Animations (*.dmx, *.smd)", true );
			pDialog->AddActionSignalTarget( this );
			m_szImportTo = pSet->name;
			pDialog->DoModal( false );
		}
	}
	else if ( !V_stricmp( c, "delete" ) )
	{
		const sfm::AnimSet *pSet = pEditor->SelectedSet();
		if ( pSet && !s.RemoveAnimSet( nShot, pSet->element ) )
			p->SetStatus( "The shot is using this camera" );
		else if ( pSet )
		{
			pEditor->SelectNothing();
			p->Changed();
		}
	}
	else if ( !V_stricmp( c, "addcamera" ) || !V_stricmp( c, "addlight" ) )
	{
		// They start out as the view of the first viewport
		bool bCamera = !V_stricmp( c, "addcamera" );
		SFMView_t view;
		pEditor->GetViewportCamera( 0, view );
		s.BeginUndo( bCamera ? "Add camera" : "Add light" );
		sfm::DmxElement *e = bCamera ? s.AddCamera( nShot, "camera1" ) : s.AddLight( nShot, "light1" );
		if ( e )
			s.KeyTransform( nShot, e->Elem( "transform" ), p->GetTime(), FromView( view.origin, view.angles ) );
		s.EndUndo();
		p->Changed();
		if ( e )
		{
			pEditor->SelectByTarget( e, NULL );
			p->SetStatus( "Added %s", e->name.c_str() );
		}
	}
	else
		Warning( "Unknown filmmaker command \"%s\"\n", pszCommand );
}

//-----------------------------------------------------------------------------
// The menu of an object, in the viewports and in the animation set editor
//-----------------------------------------------------------------------------
void SFM_ShowObjectMenu( bool bObject )
{
	Panel *pTo = SFM_Workspace();
	Menu *pMenu = new Menu( pTo, "ObjectMenu" );
	const sfm::AnimSet *pSet = bObject ? SFMEd()->SelectedSet() : NULL;
	#define ITEM( menu, text, command ) menu->AddMenuItem( text, new KeyValues( "Command", "command", command ), pTo )
	if ( pSet && pSet->target )
	{
		if ( pSet->target->type == "DmeGameModel" )
		{
			if ( pSet->target->Elems( "materials" ).empty() )
				ITEM( pMenu, "Add override materials", "materials" );
			else
				ITEM( pMenu, "Remove override materials", "nomaterials" );
			ITEM( pMenu, "Import sequence...", "sequences" );
			ITEM( pMenu, "Import animation...", "importanim" );
		}
		else if ( pSet->target->type == "DmeCamera" )
			ITEM( pMenu, "Look through in the primary viewport", "lookthrough" );

		Menu *pScripts = new Menu( pMenu, "Scripts" );
		const std::vector<std::string> &scripts = SFM()->Scripts();
		for ( size_t i = 0; i < scripts.size(); ++i )
			ITEM( pScripts, scripts[i].substr( 0, scripts[i].size() - 3 ).c_str(), ( "script " + scripts[i] ).c_str() );
		if ( scripts.empty() )
			ITEM( pScripts, "None found. Put .py files into mod_sfm/scripts/sfm/animset", "" );
		pScripts->SetNumberOfVisibleItems( 30 );
		pMenu->AddCascadingMenuItem( "Rig scripts", pTo, pScripts );
		if ( SFM()->GetSession().RigOf( SFMEd()->Shot(), pSet->element ) )
			ITEM( pMenu, "Detach rig", "detachrig" );
		pMenu->AddSeparator();
		ITEM( pMenu, "View in Element Viewer", "viewelement" );
		pMenu->AddSeparator();
	}
	ITEM( pMenu, "Add model...", "addmodel" );
	ITEM( pMenu, "Add camera", "addcamera" );
	ITEM( pMenu, "Add light", "addlight" );
	if ( pSet )
	{
		pMenu->AddSeparator();
		ITEM( pMenu, "Delete", "delete" );
	}
	#undef ITEM
	SFM_ShowMenu( pMenu );
}

//-----------------------------------------------------------------------------
// Startup. TF2 hands its own menu to the game UI here; we hand over an empty panel
// and put the workspace on top.
//-----------------------------------------------------------------------------
void SFM_AttachToGameUI( void *pGameUI )
{
	Panel *pEmpty = new Panel( NULL, "SFMNoMenu" );
	pEmpty->SetPaintBackgroundEnabled( false );
	pEmpty->SetBounds( 0, 0, 1, 1 );
	pEmpty->SetAutoDelete( false );
	( (IGameUI *)pGameUI )->SetMainMenuOverride( pEmpty->GetVPanel() );
	if ( !s_pWorkspace )
		new CSFMWorkspace( enginevgui->GetPanel( PANEL_TOOLS ) );
}

CON_COMMAND( sfm_ui, "sfm_ui <command>: anything the filmmaker's menus can do" )
{
	SFM_Command( args.ArgS() );
}
