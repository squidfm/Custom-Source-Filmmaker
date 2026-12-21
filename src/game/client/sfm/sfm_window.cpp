//========= Custom Source Filmmaker ============//
//
// Purpose: Lets the window be resized and maximized. The engine only makes windows of a
//          fixed size, but it can change its picture size while running, so when the
//          window has a new size it is told to follow.
//
//==============================================//
#ifdef _WIN32
#include <windows.h>
#endif
#include <stdio.h>

void SFM_EngineCommand( const char *pszCommand );		// sfm_workspace.cpp
void SFM_PictureSize( int &w, int &h );
bool SFM_MayResize();

#ifdef _WIN32
static BOOL CALLBACK FindMainWindow( HWND hWnd, LPARAM lParam )
{
	DWORD nProcess = 0;
	char szClass[64] = "";
	GetWindowThreadProcessId( hWnd, &nProcess );
	GetClassNameA( hWnd, szClass, sizeof( szClass ) );
	if ( nProcess != GetCurrentProcessId() || strcmp( szClass, "Valve001" ) )
		return TRUE;
	*(HWND *)lParam = hWnd;
	return FALSE;
}
#endif

void SFM_UpdateWindow()
{
#ifdef _WIN32
	static HWND s_hWnd;
	static DWORD s_nChanged;
	static int s_nSeenW, s_nSeenH;
	static RECT s_Wanted;
	static bool s_bRestore, s_bMaximized;
	if ( !s_hWnd || !IsWindow( s_hWnd ) )
	{
		s_hWnd = NULL;
		EnumWindows( FindMainWindow, (LPARAM)&s_hWnd );
	}
	if ( !s_hWnd || IsIconic( s_hWnd ) || !SFM_MayResize() )
		return;
	LONG nStyle = GetWindowLongA( s_hWnd, GWL_STYLE );
	if ( !( nStyle & WS_CAPTION ) || ( nStyle & WS_POPUP ) )
		return;		// started with -noborder or full screen; that's what somebody wanted

	// The engine sets the style anew whenever it changes the size
	const LONG nExtra = WS_THICKFRAME | WS_MAXIMIZEBOX | WS_MINIMIZEBOX;
	if ( ( nStyle & nExtra ) != nExtra )
	{
		// Adding a frame must not take anything from the picture
		RECT client, frame;
		GetClientRect( s_hWnd, &client );
		GetWindowRect( s_hWnd, &frame );
		SetWindowLongA( s_hWnd, GWL_STYLE, nStyle | nExtra );
		RECT need = { 0, 0, client.right, client.bottom };
		AdjustWindowRect( &need, nStyle | nExtra, FALSE );
		SetWindowPos( s_hWnd, NULL, frame.left, frame.top, need.right - need.left, need.bottom - need.top, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED );
	}
	int w, h;
	SFM_PictureSize( w, h );
	RECT client;
	GetClientRect( s_hWnd, &client );
	if ( s_bRestore && client.right == w && client.bottom == h )
	{
		// The engine centers a window it has changed; put it back
		s_bRestore = false;
		if ( s_bMaximized )
			ShowWindow( s_hWnd, SW_MAXIMIZE );
		else
			SetWindowPos( s_hWnd, NULL, s_Wanted.left, s_Wanted.top, 0, 0, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE );
		return;
	}
	if ( client.right != s_nSeenW || client.bottom != s_nSeenH )
	{
		s_nSeenW = client.right;
		s_nSeenH = client.bottom;
		s_nChanged = GetTickCount();
	}

	// Not while the frame is being dragged
	bool bDragging = ( GetAsyncKeyState( VK_LBUTTON ) & 0x8000 ) != 0;
	if ( bDragging || ( client.right == w && client.bottom == h ) || client.right < 640 || client.bottom < 400 || GetTickCount() - s_nChanged < 250 )
		return;
	s_nChanged = GetTickCount();
	s_bRestore = true;
	s_bMaximized = IsZoomed( s_hWnd ) != 0;
	GetWindowRect( s_hWnd, &s_Wanted );
	char szCommand[64];
	_snprintf_s( szCommand, sizeof( szCommand ), _TRUNCATE, "mat_setvideomode %d %d 1\n", (int)client.right, (int)client.bottom );
	SFM_EngineCommand( szCommand );
#endif
}
