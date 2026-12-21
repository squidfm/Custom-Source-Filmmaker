//========= Custom Source Filmmaker ============//
//
// Purpose: The filmmaker window: timeline, transport and file handling.
//
//==============================================//
#include "cbase.h"
#include "ienginevgui.h"
#include "sfm_client.h"
#include "../../../sfm/session.h"

#include <vgui/ISurface.h>
#include <vgui/IScheme.h>
#include <vgui/IInput.h>
#include <vgui/ILocalize.h>
#include <vgui/IVGui.h>
#include <vgui_controls/Frame.h>
#include <vgui_controls/Button.h>
#include <vgui_controls/Label.h>
#include <vgui_controls/FileOpenDialog.h>
#include <vgui_controls/QueryBox.h>

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

using namespace vgui;

//-----------------------------------------------------------------------------
// Shots along the session, with a playhead that can be dragged
//-----------------------------------------------------------------------------
class CSFMTimeline : public Panel
{
	DECLARE_CLASS_SIMPLE( CSFMTimeline, Panel );
public:
	CSFMTimeline( Panel *pParent, const char *pszName ) : Panel( pParent, pszName ), m_bDragging( false ), m_hFont( INVALID_FONT ) {}

	virtual void ApplySchemeSettings( IScheme *pScheme )
	{
		BaseClass::ApplySchemeSettings( pScheme );
		m_hFont = pScheme->GetFont( "DefaultSmall", IsProportional() );
		SetBgColor( Color( 38, 38, 38, 255 ) );
		SetPaintBackgroundEnabled( true );
	}

	virtual void Paint()
	{
		int w, h;
		GetSize( w, h );
		if ( !SFM()->IsOpen() )
			return;
		const sfm::Session &session = SFM()->GetSession();
		double flLength = MAX( sfm::TimeToSeconds( session.Duration() ), 0.001 );
		int nTall = surface()->GetFontTall( m_hFont );
		int nRuler = nTall + 4;

		// Ruler: the smallest round step that leaves room for its labels
		static const double steps[] = { 0.1, 0.25, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800, 3600 };
		double flStep = steps[ ARRAYSIZE( steps ) - 1 ];
		for ( int i = 0; i < ARRAYSIZE( steps ); ++i )
		{
			if ( steps[i] / flLength * w >= 50 )
			{
				flStep = steps[i];
				break;
			}
		}
		surface()->DrawSetTextFont( m_hFont );
		surface()->DrawSetTextColor( 150, 150, 150, 255 );
		for ( int i = 0; i * flStep <= flLength && i < 10000; ++i )
		{
			int x = (int)( i * flStep / flLength * w );
			surface()->DrawSetColor( 80, 80, 80, 255 );
			surface()->DrawLine( x, 0, x, nRuler );
			wchar_t text[32];
			V_snwprintf( text, ARRAYSIZE( text ), L"%.4g", i * flStep );
			surface()->DrawSetTextPos( x + 3, 1 );
			surface()->DrawPrintText( text, V_wcslen( text ) );
		}

		for ( size_t i = 0; i < session.Shots().size(); ++i )
		{
			const sfm::Shot &s = session.Shots()[i];
			int x0 = (int)( sfm::TimeToSeconds( s.start ) / flLength * w );
			int x1 = (int)( sfm::TimeToSeconds( s.start + s.duration ) / flLength * w );
			if ( (int)i == session.ActiveShot() )
				surface()->DrawSetColor( 94, 122, 158, 255 );
			else
				surface()->DrawSetColor( 66, 82, 102, 255 );
			surface()->DrawFilledRect( x0, nRuler + 2, MAX( x1 - 1, x0 + 1 ), h - 2 );
			if ( x1 - x0 > 30 )
			{
				wchar_t name[64];
				g_pVGuiLocalize->ConvertANSIToUnicode( s.name.c_str(), name, sizeof( name ) );
				int nChars = MIN( V_wcslen( name ), ( x1 - x0 - 10 ) / MAX( surface()->GetCharacterWidth( m_hFont, 'n' ), 1 ) );
				surface()->DrawSetTextColor( 230, 230, 230, 255 );
				surface()->DrawSetTextPos( x0 + 5, nRuler + 5 );
				surface()->DrawPrintText( name, MAX( nChars, 0 ) );
			}
		}

		int x = (int)( sfm::TimeToSeconds( SFM()->GetTime() ) / flLength * w );
		x = clamp( x, 0, w - 2 );
		surface()->DrawSetColor( 255, 176, 64, 255 );
		surface()->DrawFilledRect( x, 0, x + 2, h );
	}

	virtual void OnMousePressed( MouseCode code )
	{
		if ( code != MOUSE_LEFT || !SFM()->IsOpen() )
			return;
		m_bDragging = true;
		input()->SetMouseCapture( GetVPanel() );
		int x, y;
		input()->GetCursorPos( x, y );
		ScreenToLocal( x, y );
		Scrub( x );
	}
	virtual void OnMouseReleased( MouseCode code )
	{
		if ( m_bDragging && code == MOUSE_LEFT )
		{
			m_bDragging = false;
			input()->SetMouseCapture( NULL );
		}
	}
	virtual void OnMouseCaptureLost()			{ m_bDragging = false; BaseClass::OnMouseCaptureLost(); }
	virtual void OnCursorMoved( int x, int y )	{ if ( m_bDragging ) Scrub( x ); }

private:
	void Scrub( int x )
	{
		int w = MAX( GetWide(), 1 );
		SFM()->Play( false );
		SFM()->SetTime( (int)( (double)clamp( x, 0, w ) / w * SFM()->GetSession().Duration() ) );
	}

	bool	m_bDragging;
	HFont	m_hFont;
};

//-----------------------------------------------------------------------------
class CSFMPanel : public Frame
{
	DECLARE_CLASS_SIMPLE( CSFMPanel, Frame );
public:
	CSFMPanel( VPANEL parent ) : BaseClass( NULL, "SFMPanel" )
	{
		SetParent( parent );
		SetScheme( scheme()->LoadSchemeFromFileEx( parent, "resource/SourceScheme.res", "SourceScheme" ) );
		SetKeyBoardInputEnabled( true );
		SetMouseInputEnabled( true );
		SetProportional( false );
		SetMinimumSize( 640, 150 );
		SetSizeable( true );
		SetDeleteSelfOnClose( false );
		SetTitle( "Source Filmmaker", true );

		m_pTimeline = new CSFMTimeline( this, "Timeline" );
		m_pTime = new Label( this, "Time", "" );
		m_pStatus = new Label( this, "Status", "" );
		static const struct { const char *text, *command; } s_Buttons[ NUM_BUTTONS ] =
		{
			{ "New", "new" }, { "Open...", "open" }, { "Save", "save" }, { "Save as...", "saveas" },
			{ "Play", "play" }, { "Camera", "camera" }, { "Key camera", "key" }, { "Add light", "light" }, { "Render", "render" },
		};
		for ( int i = 0; i < NUM_BUTTONS; ++i )
		{
			m_pButtons[i] = new Button( this, s_Buttons[i].command, s_Buttons[i].text, this, s_Buttons[i].command );
			m_pButtons[i]->SetContentAlignment( Label::a_center );
		}

		int sw, sh;
		surface()->GetScreenSize( sw, sh );
		int w = clamp( sw - 40, 640, 1400 );
		SetBounds( ( sw - w ) / 2, sh - 190, w, 170 );
		ivgui()->AddTickSignal( GetVPanel(), 50 );
	}

	virtual void PerformLayout()
	{
		BaseClass::PerformLayout();
		int x, y, w, h;
		GetClientArea( x, y, w, h );
		int bw = ( w - 4 * ( NUM_BUTTONS - 1 ) ) / NUM_BUTTONS;
		for ( int i = 0; i < NUM_BUTTONS; ++i )
			m_pButtons[i]->SetBounds( x + i * ( bw + 4 ), y, bw, 24 );
		m_pTime->SetBounds( x, y + 28, 200, 20 );
		m_pStatus->SetBounds( x + 204, y + 28, w - 204, 20 );
		m_pTimeline->SetBounds( x, y + 52, w, MAX( h - 52, 30 ) );
	}

	virtual void OnTick()
	{
		BaseClass::OnTick();
		if ( !IsVisible() )
			return;
		CSFMClient *p = SFM();
		bool bOpen = p->IsOpen(), bRender = p->IsRendering();
		char sz[MAX_PATH + 64];
		if ( bOpen )
		{
			V_sprintf_safe( sz, "Source Filmmaker - %s%s", *p->FileName() ? V_UnqualifiedFileName( p->FileName() ) : "unsaved session", p->IsModified() ? " *" : "" );
			SetTitle( sz, true );
			V_sprintf_safe( sz, "%.2f / %.2f s", sfm::TimeToSeconds( p->GetTime() ), sfm::TimeToSeconds( p->GetSession().Duration() ) );
			m_pTime->SetText( sz );
		}
		else
		{
			SetTitle( "Source Filmmaker", true );
			m_pTime->SetText( "" );
		}
		m_pStatus->SetText( p->Status() );
		m_pButtons[ BUTTON_PLAY ]->SetText( p->IsPlaying() ? "Pause" : "Play" );
		m_pButtons[ BUTTON_CAMERA ]->SetText( p->IsCameraActive() ? "Fly around" : "Use camera" );
		m_pButtons[ BUTTON_RENDER ]->SetText( bRender ? "Stop" : "Render" );
		m_pButtons[ BUTTON_NEW ]->SetEnabled( !bRender );
		m_pButtons[ BUTTON_OPEN ]->SetEnabled( !bRender );
		for ( int i = BUTTON_SAVE; i < NUM_BUTTONS; ++i )
			m_pButtons[i]->SetEnabled( bOpen && ( !bRender || i == BUTTON_RENDER ) );
	}

	virtual void OnCommand( const char *pszCommand )
	{
		CSFMClient *p = SFM();
		if ( !V_stricmp( pszCommand, "new" ) )
		{
			if ( ConfirmDiscard( "NewSession" ) )
				OnNewSession();
		}
		else if ( !V_stricmp( pszCommand, "open" ) )
		{
			if ( ConfirmDiscard( "OpenSession" ) )
				OnOpenSession();
		}
		else if ( !V_stricmp( pszCommand, "save" ) && *p->FileName() )
			p->Save( NULL );
		else if ( !V_stricmp( pszCommand, "save" ) || !V_stricmp( pszCommand, "saveas" ) )
			FileDialog( false );
		else if ( !V_stricmp( pszCommand, "play" ) )
			p->Play( !p->IsPlaying() );
		else if ( !V_stricmp( pszCommand, "camera" ) )
			p->SetCameraActive( !p->IsCameraActive() );
		else if ( !V_stricmp( pszCommand, "key" ) )
			p->KeyCamera();
		else if ( !V_stricmp( pszCommand, "light" ) )
			engine->ClientCmd_Unrestricted( "sfm_addlight\n" );
		else if ( !V_stricmp( pszCommand, "render" ) )
		{
			if ( p->IsRendering() )
				p->StopRender();
			else
				p->StartRender( "render", 24.0f, 8, 0.5f );
		}
		else
			BaseClass::OnCommand( pszCommand );
	}

	MESSAGE_FUNC( OnNewSession, "NewSession" )		{ SFM()->New( 60.0f ); }
	MESSAGE_FUNC( OnOpenSession, "OpenSession" )	{ FileDialog( true ); }
	MESSAGE_FUNC_CHARPTR( OnFileSelected, "FileSelected", fullpath )
	{
		if ( m_bOpening )
			SFM()->Open( fullpath );
		else
			SFM()->Save( fullpath );
	}

private:
	enum { BUTTON_NEW, BUTTON_OPEN, BUTTON_SAVE, BUTTON_SAVEAS, BUTTON_PLAY, BUTTON_CAMERA, BUTTON_KEY, BUTTON_LIGHT, BUTTON_RENDER, NUM_BUTTONS };

	// True when it's fine to go on; otherwise asks, and pszMessage arrives if the answer is yes
	bool ConfirmDiscard( const char *pszMessage )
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

	void FileDialog( bool bOpen )
	{
		m_bOpening = bOpen;
		FileOpenDialog *pDialog = new FileOpenDialog( this, bOpen ? "Open session" : "Save session as", bOpen ? FOD_OPEN : FOD_SAVE, NULL );
		pDialog->AddFilter( "*.dmx", "Sessions (*.dmx)", true );
		char szDir[MAX_PATH];
		V_ComposeFileName( engine->GetGameDirectory(), "elements/sessions", szDir, sizeof( szDir ) );
		pDialog->SetStartDirectory( szDir );
		pDialog->AddActionSignalTarget( this );
		pDialog->DoModal( false );
	}

	CSFMTimeline	*m_pTimeline;
	Label			*m_pTime, *m_pStatus;
	Button			*m_pButtons[ NUM_BUTTONS ];
	bool			m_bOpening;
};

static DHANDLE<CSFMPanel> s_hPanel;

void SFM_ShowPanel( bool bShow )
{
	if ( !s_hPanel.Get() )
	{
		if ( !bShow )
			return;
		s_hPanel = new CSFMPanel( enginevgui->GetPanel( PANEL_CLIENTDLL ) );
	}
	if ( bShow )
		s_hPanel->Activate();
	else
		s_hPanel->SetVisible( false );
}

void SFM_TogglePanel()
{
	SFM_ShowPanel( !s_hPanel.Get() || !s_hPanel->IsVisible() );
}
