//========= Custom Source Filmmaker ============//
//
// Purpose: New session, model browser and export dialogs.
//
//==============================================//
#include "cbase.h"
#include "filesystem.h"
#include "sfm_ui.h"
#include "../../../sfm/vpk.h"

#include <vgui_controls/Frame.h>
#include <vgui_controls/Label.h>
#include <vgui_controls/TextEntry.h>
#include <vgui_controls/ScrollBar.h>
#include <vgui_controls/CheckButton.h>
#include "matsys_controls/mdlpanel.h"

// memdbgon must be the last include file in a .cpp file!!!
#include "tier0/memdbgon.h"

using namespace vgui;

//-----------------------------------------------------------------------------
// All files of a kind in every mounted folder and VPK. The file system can only search
// VPKs folder by folder, which takes minutes for all of TF2, so their directories are read
// here. Done bit by bit, and only once.
//-----------------------------------------------------------------------------
class CSFMFileIndex
{
public:
	CSFMFileIndex( const char *pszFolder, const char *pszExtension, bool bRecursive )
		: m_Folder( pszFolder ), m_Extension( pszExtension ), m_bRecursive( bRecursive ), m_bStarted( false ) {}

	std::vector<std::string> files;
	bool Done() const { return m_bStarted && m_Vpks.empty() && m_Folders.empty(); }

	// True when files has changed
	bool Work( double flSeconds )
	{
		if ( Done() )
			return false;
		if ( !m_bStarted )
			Start();
		double flEnd = Plat_FloatTime() + flSeconds;
		size_t nBefore = files.size();
		do
		{
			if ( !m_Vpks.empty() )
			{
				std::string path = m_Vpks.back();
				m_Vpks.pop_back();
				ReadVpk( path );
			}
			else if ( !m_Folders.empty() )
			{
				Folder_t f = m_Folders.back();
				m_Folders.pop_back();
				ReadFolder( f );
			}
		} while ( !Done() && Plat_FloatTime() < flEnd );
		if ( files.size() != nBefore || Done() )
		{
			std::sort( files.begin(), files.end() );
			return true;
		}
		return false;
	}

private:
	struct Folder_t { std::string root, dir; };		// where it is on disk, and in the game

	void Add( const std::string &file )
	{
		std::string lower = file;
		std::transform( lower.begin(), lower.end(), lower.begin(), []( char c ) { return c >= 'A' && c <= 'Z' ? (char)( c + 32 ) : c; } );
		if ( m_Seen.insert( lower ).second )
			files.push_back( file );
	}

	void Start()
	{
		m_bStarted = true;
		std::vector<char> paths( 64 * 1024 );
		g_pFullFileSystem->GetSearchPath( "GAME", true, paths.data(), (int)paths.size() );
		CUtlStringList list;
		V_SplitString( paths.data(), ";", list );
		FOR_EACH_VEC_BACK( list, i )
		{
			char szPath[MAX_PATH];
			V_strcpy_safe( szPath, list[i] );
			V_StripTrailingSlash( szPath );
			if ( !szPath[0] || !V_IsAbsolutePath( szPath ) )
				continue;
			const char *pszExt = V_GetFileExtension( szPath );
			if ( pszExt && !V_stricmp( pszExt, "vpk" ) )
			{
				AddVpk( szPath );
				continue;
			}
			if ( pszExt && !V_stricmp( pszExt, "bsp" ) )
				continue;
			Folder_t f = { szPath, m_Folder };
			m_Folders.push_back( f );

			// Not every version of the file system names its VPKs there. They are always next to loose files.
			FileFindHandle_t h;
			for ( const char *p = g_pFullFileSystem->FindFirstEx( ( f.root + "/*_dir.vpk" ).c_str(), NULL, &h ); p; p = g_pFullFileSystem->FindNext( h ) )
				AddVpk( ( f.root + "/" + p ).c_str() );
			g_pFullFileSystem->FindClose( h );
		}
	}

	void AddVpk( const char *pszPath )
	{
		// tf2_misc.vpk stands for tf2_misc_dir.vpk, 000.vpk, 001.vpk...
		std::string path = pszPath;
		if ( !V_stristr( pszPath, "_dir.vpk" ) && path.size() > 4 )
		{
			std::string dir = path.substr( 0, path.size() - 4 ) + "_dir.vpk";
			if ( g_pFullFileSystem->FileExists( dir.c_str() ) )
				path = dir;
		}
		for ( size_t i = 0; i < path.size(); ++i )
		{
			if ( path[i] == '\\' )
				path[i] = '/';
		}
		for ( size_t i = 0; i < m_Vpks.size(); ++i )
		{
			if ( !V_stricmp( m_Vpks[i].c_str(), path.c_str() ) )
				return;
		}
		m_Vpks.push_back( path );
	}

	void ReadVpk( const std::string &path )
	{
		FileHandle_t f = g_pFullFileSystem->Open( path.c_str(), "rb" );
		if ( !f )
			return;
		// Only the directory at the start; a VPK in one piece can be gigabytes
		unsigned char header[12];
		unsigned int nSize = g_pFullFileSystem->Size( f ), nTree = 0;
		if ( g_pFullFileSystem->Read( header, sizeof( header ), f ) == sizeof( header ) )
			nTree = header[8] | header[9] << 8 | header[10] << 16 | (unsigned int)header[11] << 24;
		nSize = MIN( nSize, MIN( nTree, 256u << 20 ) + 28 );
		std::vector<unsigned char> data( nSize );
		g_pFullFileSystem->Seek( f, 0, FILESYSTEM_SEEK_HEAD );
		int nRead = nSize ? g_pFullFileSystem->Read( data.data(), nSize, f ) : 0;
		g_pFullFileSystem->Close( f );
		std::vector<std::string> found;
		sfm::ListVpk( data.data(), MAX( nRead, 0 ), m_Folder, m_Extension, found );
		for ( size_t i = 0; i < found.size(); ++i )
			Add( found[i] );
	}

	void ReadFolder( const Folder_t &f )
	{
		FileFindHandle_t h;
		for ( const char *p = g_pFullFileSystem->FindFirstEx( ( f.root + "/" + f.dir + "/*" ).c_str(), NULL, &h ); p; p = g_pFullFileSystem->FindNext( h ) )
		{
			if ( p[0] == '.' )
				continue;
			if ( g_pFullFileSystem->FindIsDirectory( h ) )
			{
				Folder_t sub = { f.root, f.dir + "/" + p };
				if ( m_bRecursive && sub.dir.size() < 200 )
					m_Folders.push_back( sub );
				continue;
			}
			const char *pszExt = V_GetFileExtension( p );
			if ( pszExt && !V_stricmp( pszExt, m_Extension.c_str() ) )
				Add( f.dir + "/" + p );
		}
		g_pFullFileSystem->FindClose( h );
	}

	std::string				m_Folder, m_Extension;
	bool					m_bRecursive, m_bStarted;
	std::vector<std::string> m_Vpks;
	std::vector<Folder_t>	m_Folders;
	std::set<std::string>	m_Seen;
};

static CSFMFileIndex *Models()
{
	static CSFMFileIndex *s_p = new CSFMFileIndex( "models", "mdl", true );
	return s_p;
}
static CSFMFileIndex *Maps()
{
	static CSFMFileIndex *s_p = new CSFMFileIndex( "maps", "bsp", false );
	return s_p;
}

//-----------------------------------------------------------------------------
// A list that only looks at the rows it shows, and can be filtered
//-----------------------------------------------------------------------------
class CSFMFileList : public Panel
{
	DECLARE_CLASS_SIMPLE( CSFMFileList, Panel );
public:
	enum { ROW = 16 };
	CSFMFileList( Panel *pParent, CSFMFileIndex *pIndex, int nSkip ) : BaseClass( pParent, "FileList" ), m_pIndex( pIndex ), m_nSkip( nSkip ), m_nSelected( -1 ), m_hFont( INVALID_FONT )
	{
		m_pBar = new ScrollBar( this, "Bar", true );
		Refresh();
	}
	virtual void ApplySchemeSettings( IScheme *pScheme )
	{
		BaseClass::ApplySchemeSettings( pScheme );
		m_hFont = pScheme->GetFont( "Default", false );
		SetBgColor( SFM_COLOR_FIELD );
		SetPaintBackgroundEnabled( true );
	}
	void SetFilter( const char *pszFilter )
	{
		m_Filter.clear();
		CUtlStringList words;
		V_SplitString( pszFilter, " ", words );
		FOR_EACH_VEC( words, i )
		{
			if ( words[i][0] )
				m_Filter.push_back( words[i] );
		}
		Refresh();
		m_pBar->SetValue( 0 );
	}
	const char *Selected() const { return m_nSelected >= 0 && m_nSelected < (int)m_Shown.size() ? m_pIndex->files[ m_Shown[ m_nSelected ] ].c_str() : ""; }
	int Shown() const { return (int)m_Shown.size(); }

	virtual void OnThink()
	{
		if ( m_pIndex->Work( 0.02 ) )
			Refresh();
		m_pBar->SetBounds( GetWide() - 14, 0, 14, GetTall() );
		m_pBar->SetRange( 0, (int)m_Shown.size() * ROW );
		m_pBar->SetRangeWindow( GetTall() );
		m_pBar->SetButtonPressedScrollValue( ROW );
	}
	virtual void Paint()
	{
		int nFirst = m_pBar->GetValue() / ROW;
		for ( int i = nFirst; i < (int)m_Shown.size() && i <= nFirst + GetTall() / ROW + 1; ++i )
		{
			int y = i * ROW - m_pBar->GetValue();
			if ( i == m_nSelected )
			{
				surface()->DrawSetColor( SFM_COLOR_SELECT );
				surface()->DrawFilledRect( 0, y, GetWide() - 14, y + ROW );
			}
			SFM_DrawText( m_hFont, 6, y + 1, SFM_COLOR_TEXT, 1, m_pIndex->files[ m_Shown[i] ].c_str() + m_nSkip );
		}
	}
	virtual void OnMousePressed( MouseCode code )
	{
		int x, y;
		input()->GetCursorPos( x, y );
		ScreenToLocal( x, y );
		Select( ( y + m_pBar->GetValue() ) / ROW );
	}
	virtual void OnMouseDoublePressed( MouseCode code )
	{
		OnMousePressed( code );
		if ( *Selected() )
			PostActionSignal( new KeyValues( "Command", "command", "ok" ) );
	}
	virtual void OnMouseWheeled( int delta ) { m_pBar->SetValue( m_pBar->GetValue() - delta * ROW * 3 ); }
	void Select( int n )
	{
		if ( n < 0 || n >= (int)m_Shown.size() )
			return;
		m_nSelected = n;
		PostActionSignal( new KeyValues( "FileListSelected" ) );
	}

private:
	void Refresh()
	{
		std::string selected = Selected();
		m_nSelected = -1;
		m_Shown.clear();
		for ( size_t i = 0; i < m_pIndex->files.size(); ++i )
		{
			bool bShow = true;
			for ( size_t f = 0; f < m_Filter.size() && bShow; ++f )
				bShow = V_stristr( m_pIndex->files[i].c_str() + m_nSkip, m_Filter[f].c_str() ) != NULL;
			if ( !bShow )
				continue;
			if ( m_pIndex->files[i] == selected )
				m_nSelected = (int)m_Shown.size();
			m_Shown.push_back( (int)i );
		}
	}

	CSFMFileIndex		*m_pIndex;
	int					m_nSkip, m_nSelected;
	std::vector<int>	m_Shown;
	std::vector<std::string> m_Filter;
	ScrollBar			*m_pBar;
	HFont				m_hFont;
};

class CSFMDialog : public Frame
{
	DECLARE_CLASS_SIMPLE( CSFMDialog, Frame );
public:
	CSFMDialog( const char *pszTitle, int w, int h ) : BaseClass( SFM_Workspace(), "SFMDialog" )
	{
		SetScheme( SFM_Workspace()->GetScheme() );
		SetProportional( false );
		SetTitle( pszTitle, true );
		SetDeleteSelfOnClose( true );
		SetMinimizeButtonVisible( false );
		SetMaximizeButtonVisible( false );
		SetMinimumSize( 320, 200 );
		SetSize( w, h );
		MoveToCenterOfScreen();
		m_pOk = new Button( this, "Ok", "OK", this, "ok" );
		m_pCancel = new Button( this, "Cancel", "Cancel", this, "Close" );
		m_pOk->SetContentAlignment( Label::a_center );
		m_pCancel->SetContentAlignment( Label::a_center );
	}
	virtual void PerformLayout()
	{
		BaseClass::PerformLayout();
		m_pCancel->SetBounds( GetWide() - 108, GetTall() - 36, 96, 26 );
		m_pOk->SetBounds( GetWide() - 212, GetTall() - 36, 96, 26 );
	}
protected:
	Button *m_pOk, *m_pCancel;
};

class CSFMNewSessionDialog : public CSFMDialog
{
	DECLARE_CLASS_SIMPLE( CSFMNewSessionDialog, CSFMDialog );
public:
	CSFMNewSessionDialog() : BaseClass( "New session", 460, 520 )
	{
		m_pLabels[0] = new Label( this, "", "Map" );
		m_pLabels[1] = new Label( this, "", "Length in seconds" );
		m_pFilter = new TextEntry( this, "Filter" );
		m_pFilter->AddActionSignalTarget( this );
		m_pLength = new TextEntry( this, "Length" );
		m_pLength->SetText( "60" );
		m_pList = new CSFMFileList( this, Maps(), 5 );
		m_pList->AddActionSignalTarget( this );
		m_pOk->SetText( "Create" );
	}
	virtual void PerformLayout()
	{
		BaseClass::PerformLayout();
		int w = GetWide(), h = GetTall();
		m_pLabels[0]->SetBounds( 14, 34, 60, 22 );
		m_pFilter->SetBounds( 80, 34, w - 94, 22 );
		m_pList->SetBounds( 14, 62, w - 28, h - 142 );
		m_pLabels[1]->SetBounds( 14, h - 70, 130, 22 );
		m_pLength->SetBounds( 150, h - 70, 80, 22 );
	}
	virtual void OnThink() { BaseClass::OnThink(); m_pOk->SetEnabled( *m_pList->Selected() != 0 ); }
	MESSAGE_FUNC( OnTextChanged, "TextChanged" )
	{
		char sz[128];
		m_pFilter->GetText( sz, sizeof( sz ) );
		m_pList->SetFilter( sz );
	}
	virtual void OnCommand( const char *pszCommand )
	{
		if ( V_stricmp( pszCommand, "ok" ) )
		{
			BaseClass::OnCommand( pszCommand );
			return;
		}
		char sz[32];
		m_pLength->GetText( sz, sizeof( sz ) );
		float flSeconds = V_atof( sz );
		if ( *m_pList->Selected() && flSeconds > 0 && SFM()->New( m_pList->Selected(), flSeconds ) )
			Close();
	}
private:
	Label		*m_pLabels[2];
	TextEntry	*m_pFilter, *m_pLength;
	CSFMFileList *m_pList;
};

class CSFMModelDialog : public CSFMDialog
{
	DECLARE_CLASS_SIMPLE( CSFMModelDialog, CSFMDialog );
public:
	CSFMModelDialog() : BaseClass( "Model browser", 980, 640 )
	{
		m_pFilterLabel = new Label( this, "", "Search" );
		m_pFilter = new TextEntry( this, "Filter" );
		m_pFilter->AddActionSignalTarget( this );
		m_pList = new CSFMFileList( this, Models(), 7 );
		m_pList->AddActionSignalTarget( this );
		m_pPreview = new CMDLPanel( this, "Preview" );
		m_pInfo = new Label( this, "Info", "" );
		m_pOk->SetText( "Add" );
		m_pCancel->SetText( "Close" );
	}
	virtual void Activate() { BaseClass::Activate(); m_pFilter->RequestFocus(); }
	virtual void PerformLayout()
	{
		BaseClass::PerformLayout();
		int w = GetWide(), h = GetTall(), lw = (int)( w * 0.52f );
		m_pFilterLabel->SetBounds( 14, 34, 60, 22 );
		m_pFilter->SetBounds( 74, 34, lw - 60, 22 );
		m_pList->SetBounds( 14, 62, lw, h - 110 );
		m_pPreview->SetBounds( lw + 24, 62, w - lw - 38, h - 110 );
		m_pInfo->SetBounds( 14, h - 36, w - 240, 24 );
	}
	virtual void OnThink()
	{
		BaseClass::OnThink();
		m_pOk->SetEnabled( *m_pList->Selected() != 0 );
		char sz[128];
		V_sprintf_safe( sz, Models()->Done() ? "%d models" : "%d models, still looking...", m_pList->Shown() );
		m_pInfo->SetText( sz );
	}
	MESSAGE_FUNC( OnTextChanged, "TextChanged" )
	{
		char sz[128];
		m_pFilter->GetText( sz, sizeof( sz ) );
		m_pList->SetFilter( sz );
	}
	MESSAGE_FUNC( OnSelected, "FileListSelected" )
	{
		SFM_PrepareModel( m_pList->Selected() );
		m_pPreview->SetMDL( m_pList->Selected() );
		m_pPreview->LookAtMDL();
	}
	virtual void OnCommand( const char *pszCommand )
	{
		if ( V_stricmp( pszCommand, "ok" ) )
		{
			BaseClass::OnCommand( pszCommand );
			return;
		}
		SFMView_t view;
		if ( !*m_pList->Selected() || !SFMEd()->GetViewportCamera( 0, view ) )
			return;
		Vector origin;
		SFM_PlaceInView( view, origin );
		if ( SFM()->AddModel( m_pList->Selected(), origin, QAngle( 0, view.angles.y + 180.0f, 0 ) ) )
			Close();
	}
private:
	Label		*m_pFilterLabel, *m_pInfo;
	TextEntry	*m_pFilter;
	CSFMFileList *m_pList;
	CMDLPanel	*m_pPreview;
};

class CSFMRenderDialog : public CSFMDialog
{
	DECLARE_CLASS_SIMPLE( CSFMRenderDialog, CSFMDialog );
public:
	enum { FIELDS = 6 };
	CSFMRenderDialog() : BaseClass( "Export images", 420, 300 )
	{
		static const char *labels[ FIELDS ][2] = { { "Folder in renders", "film" }, { "Width", "1280" }, { "Height", "720" }, { "Frames per second", "24" }, { "Samples (motion blur)", "8" }, { "Shutter, 0 to 1", "0.5" } };
		for ( int i = 0; i < FIELDS; ++i )
		{
			m_pLabels[i] = new Label( this, "", labels[i][0] );
			m_pFields[i] = new TextEntry( this, "Field" );
			m_pFields[i]->SetText( labels[i][1] );
		}
		char sz[32];
		V_sprintf_safe( sz, "%g", SFMEd()->fps );
		m_pFields[3]->SetText( sz );
		m_pOk->SetText( "Export" );
	}
	virtual void PerformLayout()
	{
		BaseClass::PerformLayout();
		for ( int i = 0; i < FIELDS; ++i )
		{
			m_pLabels[i]->SetBounds( 16, 38 + i * 30, 170, 24 );
			m_pFields[i]->SetBounds( 190, 38 + i * 30, 200, 24 );
		}
	}
	virtual void OnCommand( const char *pszCommand )
	{
		if ( V_stricmp( pszCommand, "ok" ) )
		{
			BaseClass::OnCommand( pszCommand );
			return;
		}
		char f[ FIELDS ][64];
		for ( int i = 0; i < FIELDS; ++i )
			m_pFields[i]->GetText( f[i], sizeof( f[i] ) );
		for ( const char *p = f[0]; *p || p == f[0]; ++p )
		{
			if ( !V_isalnum( *p ) && *p != '_' && *p != '-' )
			{
				SFM()->SetStatus( "The folder name can only use letters, numbers, - and _" );
				return;
			}
		}
		if ( SFM()->StartRender( f[0], V_atoi( f[1] ), V_atoi( f[2] ), V_atof( f[3] ), V_atoi( f[4] ), V_atof( f[5] ) ) )
			Close();
	}
private:
	Label		*m_pLabels[ FIELDS ];
	TextEntry	*m_pFields[ FIELDS ];
};

//-----------------------------------------------------------------------------
// Animations that come with a model
//-----------------------------------------------------------------------------
class CSFMSequenceList : public Panel
{
	DECLARE_CLASS_SIMPLE( CSFMSequenceList, Panel );
public:
	enum { ROW = 16 };
	CSFMSequenceList( Panel *pParent, const std::vector<std::string> &names ) : BaseClass( pParent, "Sequences" ), m_Names( names ), m_nSelected( -1 ), m_hFont( INVALID_FONT )
	{
		m_pBar = new ScrollBar( this, "Bar", true );
		SetFilter( "" );
	}
	virtual void ApplySchemeSettings( IScheme *pScheme )
	{
		BaseClass::ApplySchemeSettings( pScheme );
		m_hFont = pScheme->GetFont( "Default", false );
		SetBgColor( SFM_COLOR_FIELD );
		SetPaintBackgroundEnabled( true );
	}
	void SetFilter( const char *pszFilter )
	{
		m_Shown.clear();
		m_nSelected = -1;
		for ( size_t i = 0; i < m_Names.size(); ++i )
		{
			if ( !m_Names[i].empty() && ( !*pszFilter || V_stristr( m_Names[i].c_str(), pszFilter ) ) )
				m_Shown.push_back( (int)i );
		}
		m_pBar->SetValue( 0 );
	}
	int Selected() const { return m_nSelected >= 0 ? m_Shown[ m_nSelected ] : -1; }
	virtual void OnThink()
	{
		m_pBar->SetBounds( GetWide() - 14, 0, 14, GetTall() );
		m_pBar->SetRange( 0, (int)m_Shown.size() * ROW );
		m_pBar->SetRangeWindow( GetTall() );
		m_pBar->SetButtonPressedScrollValue( ROW );
	}
	virtual void Paint()
	{
		int nFirst = m_pBar->GetValue() / ROW;
		for ( int i = nFirst; i < (int)m_Shown.size() && i <= nFirst + GetTall() / ROW + 1; ++i )
		{
			int y = i * ROW - m_pBar->GetValue();
			if ( i == m_nSelected )
			{
				surface()->DrawSetColor( SFM_COLOR_SELECT );
				surface()->DrawFilledRect( 0, y, GetWide() - 14, y + ROW );
			}
			SFM_DrawText( m_hFont, 6, y + 1, SFM_COLOR_TEXT, 1, m_Names[ m_Shown[i] ].c_str() );
		}
		if ( m_Shown.empty() )
			SFM_DrawText( m_hFont, 6, 6, SFM_COLOR_DIM, 1, "Nothing found" );
	}
	virtual void OnMousePressed( MouseCode code )
	{
		int x, y;
		input()->GetCursorPos( x, y );
		ScreenToLocal( x, y );
		int n = ( y + m_pBar->GetValue() ) / ROW;
		m_nSelected = n >= 0 && n < (int)m_Shown.size() ? n : -1;
	}
	virtual void OnMouseDoublePressed( MouseCode code )
	{
		OnMousePressed( code );
		if ( m_nSelected >= 0 )
			PostActionSignal( new KeyValues( "Command", "command", "ok" ) );
	}
	virtual void OnMouseWheeled( int delta ) { m_pBar->SetValue( m_pBar->GetValue() - delta * ROW * 3 ); }
private:
	std::vector<std::string> m_Names;
	std::vector<int>	m_Shown;
	int					m_nSelected;
	ScrollBar			*m_pBar;
	HFont				m_hFont;
};

class CSFMSequenceDialog : public CSFMDialog
{
	DECLARE_CLASS_SIMPLE( CSFMSequenceDialog, CSFMDialog );
public:
	CSFMSequenceDialog( const char *pszModel, const std::vector<std::string> &names ) : BaseClass( "Import sequence", 460, 560 ), m_Model( pszModel )
	{
		m_pLabel = new Label( this, "", "Search" );
		m_pFilter = new TextEntry( this, "Filter" );
		m_pFilter->AddActionSignalTarget( this );
		m_pList = new CSFMSequenceList( this, names );
		m_pList->AddActionSignalTarget( this );
		m_pInfo = new Label( this, "", "Starts at the playhead" );
		m_pOk->SetText( "Import" );
	}
	virtual void Activate() { BaseClass::Activate(); m_pFilter->RequestFocus(); }
	virtual void PerformLayout()
	{
		BaseClass::PerformLayout();
		int w = GetWide(), h = GetTall();
		m_pLabel->SetBounds( 14, 34, 60, 22 );
		m_pFilter->SetBounds( 80, 34, w - 94, 22 );
		m_pList->SetBounds( 14, 62, w - 28, h - 110 );
		m_pInfo->SetBounds( 14, h - 36, w - 240, 24 );
	}
	virtual void OnThink() { BaseClass::OnThink(); m_pOk->SetEnabled( m_pList->Selected() >= 0 ); }
	MESSAGE_FUNC( OnTextChanged, "TextChanged" )
	{
		char sz[128];
		m_pFilter->GetText( sz, sizeof( sz ) );
		m_pList->SetFilter( sz );
	}
	virtual void OnCommand( const char *pszCommand )
	{
		if ( V_stricmp( pszCommand, "ok" ) )
		{
			BaseClass::OnCommand( pszCommand );
			return;
		}
		// The session may have changed since; look the model up again
		const std::vector<sfm::AnimSet> &sets = SFMEd()->AnimSets();
		for ( size_t i = 0; i < sets.size(); ++i )
		{
			if ( sets[i].name == m_Model && sets[i].target && m_pList->Selected() >= 0 )
			{
				if ( SFM()->ImportSequence( sets[i].target, m_pList->Selected() ) )
					Close();
				return;
			}
		}
	}
private:
	std::string	m_Model;
	Label		*m_pLabel, *m_pInfo;
	TextEntry	*m_pFilter;
	CSFMSequenceList *m_pList;
};

void SFM_OpenDialog( SFMDialog_t dialog )
{
	static DHANDLE<CSFMDialog> s_hDialog;
	if ( s_hDialog.Get() )
		s_hDialog->Close();
	if ( dialog == DIALOG_NEW_SESSION )
		s_hDialog = new CSFMNewSessionDialog;
	else if ( dialog == DIALOG_MODELS )
		s_hDialog = new CSFMModelDialog;
	else if ( dialog == DIALOG_SEQUENCES )
	{
		const sfm::AnimSet *pSet = SFMEd()->SelectedSet();
		std::vector<std::string> names;
		if ( !pSet || !pSet->target || !SFM()->ModelSequences( pSet->target, names ) )
		{
			SFM()->SetStatus( "Select a model first" );
			return;
		}
		s_hDialog = new CSFMSequenceDialog( pSet->name.c_str(), names );
	}
	else
		s_hDialog = new CSFMRenderDialog;
	s_hDialog->Activate();
}
