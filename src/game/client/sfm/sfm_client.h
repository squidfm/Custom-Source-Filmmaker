//========= Custom Source Filmmaker ============//
//
// Purpose: The filmmaker inside the client: owns the open session, plays it in the
//          current map and renders it to images. Session data and animation live in
//          src/sfm, this is only the engine side.
//
//==============================================//
#ifndef SFM_CLIENT_H
#define SFM_CLIENT_H
#ifdef _WIN32
#pragma once
#endif

class CViewSetup;

// Hooks called from the regular client code
bool SFM_OverrideView( Vector &origin, QAngle &angles, float &fov );	// true if a session camera is in use
bool SFM_HideViewModel();
void SFM_OnViewRendered( const CViewSetup &view );						// 3D and post processing done, HUD not drawn yet
int  SFM_ShadowDepthTextureCount( int nDefault );

namespace sfm { class Session; }

class CSFMClient
{
public:
	virtual ~CSFMClient() {}

	virtual bool	IsOpen() const = 0;
	virtual const char *FileName() const = 0;		// "" until the session has been saved
	virtual bool	IsModified() const = 0;
	virtual sfm::Session &GetSession() = 0;

	virtual bool	New( float flSeconds ) = 0;
	virtual bool	Open( const char *pszPath ) = 0;
	virtual bool	Save( const char *pszPath ) = 0;	// NULL: same file as before
	virtual void	Close() = 0;

	virtual int		GetTime() const = 0;				// tenths of a millisecond
	virtual void	SetTime( int nTime ) = 0;
	virtual bool	IsPlaying() const = 0;
	virtual void	Play( bool bPlay ) = 0;

	// Looking through the session camera, or flying around freely
	virtual bool	IsCameraActive() const = 0;
	virtual void	SetCameraActive( bool bActive ) = 0;

	virtual bool	KeyCamera() = 0;					// at the current time, from the current view
	virtual bool	IsRendering() const = 0;
	virtual bool	StartRender( const char *pszFolder, float flFps, int nSamples, float flShutter ) = 0;
	virtual void	StopRender() = 0;
	virtual const char *Status() const = 0;				// last message, for the status bar
};

CSFMClient *SFM();

void SFM_ShowPanel( bool bShow );
void SFM_TogglePanel();

#endif // SFM_CLIENT_H
