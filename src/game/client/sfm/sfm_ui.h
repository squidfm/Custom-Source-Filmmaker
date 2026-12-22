//========= Custom Source Filmmaker ============//
//
// Purpose: Shared pieces of the filmmaker's windows.
//
//==============================================//
#ifndef SFM_UI_H
#define SFM_UI_H
#ifdef _WIN32
#pragma once
#endif

#include "sfm_client.h"
#include <vgui/ISurface.h>
#include <vgui/IScheme.h>
#include <vgui/IInput.h>
#include <vgui/IVGui.h>
#include <vgui/ILocalize.h>
#include <vgui_controls/EditablePanel.h>
#include <vgui_controls/Button.h>
#include <vgui_controls/Menu.h>

namespace vgui { class Menu; }

// Fixed colors of things that are painted by hand; controls take theirs from SFMScheme.res
#define SFM_COLOR_WINDOW	Color( 26, 26, 26, 255 )
#define SFM_COLOR_PANEL		Color( 41, 41, 41, 255 )
#define SFM_COLOR_FIELD		Color( 30, 30, 30, 255 )
#define SFM_COLOR_EDGE		Color( 18, 18, 18, 255 )
#define SFM_COLOR_LINE		Color( 62, 62, 62, 255 )
#define SFM_COLOR_SELECT	Color( 70, 88, 110, 255 )
#define SFM_COLOR_TEXT		Color( 200, 200, 200, 255 )
#define SFM_COLOR_DIM		Color( 128, 128, 128, 255 )
#define SFM_COLOR_GROUP		Color( 74, 152, 255, 255 )
#define SFM_COLOR_ACCENT	Color( 255, 176, 64, 255 )

enum SFMIcon_t
{
	ICON_NONE, ICON_ARROW, ICON_MOVE, ICON_ROTATE, ICON_SCREEN,
	ICON_SHOT_FIRST, ICON_SHOT_LAST, ICON_FRAME_BACK, ICON_FRAME_NEXT, ICON_SHOT_PREV, ICON_SHOT_NEXT,
	ICON_PLAY, ICON_PAUSE, ICON_RECORD, ICON_PLUS, ICON_GEAR,
	ICON_EYE,
	ICON_CLIPS, ICON_MOTION, ICON_GRAPH, ICON_SNAP, ICON_LINEAR, ICON_SPLINE, ICON_STEP, ICON_KEY, ICON_FRAME_ALL, ICON_BLADE,
};
void SFM_DrawIcon( SFMIcon_t icon, int x, int y, int size, Color color );

// Text at a position in the current panel. nAlign: -1 left of x, 0 centered on x, 1 right of x. Returns the width.
int SFM_DrawText( vgui::HFont font, int x, int y, Color color, int nAlign, const char *pszText );
int SFM_TextWidth( vgui::HFont font, const char *pszText );
void SFM_DrawFrame( int x0, int y0, int x1, int y1, Color fill, Color edge );

// A flat button with an icon, a text or both, which can be shown as switched on
class CSFMButton : public vgui::Button
{
	DECLARE_CLASS_SIMPLE( CSFMButton, vgui::Button );
public:
	CSFMButton( vgui::Panel *pParent, SFMIcon_t icon, const char *pszText, const char *pszCommand, const char *pszTooltip );
	void SetOn( bool bOn )			{ m_bOn = bOn; }
	void SetIcon( SFMIcon_t icon )	{ m_Icon = icon; }
	virtual void ApplySchemeSettings( vgui::IScheme *pScheme );
	virtual void PaintBackground();
	virtual void Paint();
private:
	SFMIcon_t	m_Icon;
	bool		m_bOn;
};

// One window of the workspace. Lives in a dock, which shows its title as a tab.
class CSFMPage : public vgui::EditablePanel
{
	DECLARE_CLASS_SIMPLE( CSFMPage, vgui::EditablePanel );
public:
	CSFMPage( const char *pszName, const char *pszTitle ) : BaseClass( NULL, pszName ), m_hFont( vgui::INVALID_FONT ), m_hSmall( vgui::INVALID_FONT )
	{
		V_strcpy_safe( m_szTitle, pszTitle );
		SetPaintBackgroundEnabled( true );
		SetKeyBoardInputEnabled( true );
		SetMouseInputEnabled( true );
	}
	const char *Title() const { return m_szTitle; }
	virtual void ApplySchemeSettings( vgui::IScheme *pScheme )
	{
		BaseClass::ApplySchemeSettings( pScheme );
		SetBgColor( SFM_COLOR_PANEL );
		m_hFont = pScheme->GetFont( "Default", false );
		m_hSmall = pScheme->GetFont( "DefaultVerySmall", false );
	}
	// Called while hidden behind another tab or closed
	virtual void OnPageHidden() {}

protected:
	char		m_szTitle[64];
	vgui::HFont	m_hFont, m_hSmall;
};

CSFMPage *SFM_CreateViewport( int nViewport );
CSFMPage *SFM_CreateAnimSetEditor();
CSFMPage *SFM_CreateElementViewer();
CSFMPage *SFM_CreateTimeline();
CSFMPage *SFM_CreateConsole();

enum SFMDialog_t { DIALOG_NEW_SESSION, DIALOG_MODELS, DIALOG_RENDER, DIALOG_SEQUENCES };
void SFM_OpenDialog( SFMDialog_t dialog );
void SFM_Command( const char *pszCommand );				// anything the menus can do
vgui::Panel *SFM_Workspace();
void SFM_ShowObjectMenu( bool bObject );				// for what is selected, or only for adding things
void SFM_ShowElement( sfm::DmxElement *pElement );		// in the element viewer
void SFM_UpdateWindow();								// keeps the picture as large as the window, see sfm_window.cpp
void SFM_ShowMenu( vgui::Menu *pMenu );					// as a context menu at the cursor

// Where something put "in front of" a view should stand
void SFM_PlaceInView( const SFMView_t &view, Vector &origin );

void SFM_Timecode( int nTime, char *pszOut, int nSize );	// 00:00:29.000

// Before a model is first loaded: makes models of the newer model compiler readable
void SFM_PrepareModel( const char *pszModel );

#endif // SFM_UI_H
