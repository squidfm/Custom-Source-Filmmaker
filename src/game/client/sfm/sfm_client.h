//========= Custom Source Filmmaker ============//
//
// Purpose: The filmmaker inside the client: owns the open session, shows it in the
//          current map and renders it to images. Session data and animation live in
//          src/sfm, the windows in sfm_workspace.cpp and friends.
//
//==============================================//
#ifndef SFM_CLIENT_H
#define SFM_CLIENT_H
#ifdef _WIN32
#pragma once
#endif

#include <algorithm>
#include <set>
#include <string>
#include <vector>
#include "../../../sfm/session.h"

class CViewSetup;

struct SFMView_t
{
	int		x, y, w, h;			// pixels
	Vector	origin;
	QAngle	angles;
	float	fov;				// horizontal, for exactly this rectangle
};

//-----------------------------------------------------------------------------
// Hooks called from the regular client code
//-----------------------------------------------------------------------------
enum { SFM_MAX_VIEWS = 2 };
int  SFM_GetViews( SFMView_t *pViews );						// how many times to draw the world, and from where
void SFM_ApplyView( const SFMView_t &from, CViewSetup &to, int nView );
bool SFM_ViewSetsExposure();								// for the view being drawn
void SFM_OnViewRendered( const CViewSetup &view );			// 3D and post processing done, nothing 2D drawn yet
int  SFM_ShadowDepthTextureCount( int nDefault );
void SFM_AttachToGameUI( void *pGameUI );					// takes the place of the main menu

inline Vector ToVector( const sfm::Vec3 &v )			{ return Vector( v.x, v.y, v.z ); }
inline Quaternion ToQuaternion( const sfm::Quat &q )	{ return Quaternion( q.x, q.y, q.z, q.w ); }
QAngle ToAngles( const sfm::Quat &q );
sfm::Transform FromView( const Vector &origin, const QAngle &angles );

//-----------------------------------------------------------------------------
// The session in the engine
//-----------------------------------------------------------------------------
class CSFMClient
{
public:
	virtual ~CSFMClient() {}

	virtual bool	IsOpen() const = 0;
	virtual const char *FileName() const = 0;		// "" until the session has been saved
	virtual bool	IsModified() const = 0;
	virtual sfm::Session &GetSession() = 0;

	virtual bool	New( const char *pszMap, float flSeconds ) = 0;	// loads the map if needed
	virtual bool	Open( const char *pszPath ) = 0;
	virtual bool	Save( const char *pszPath ) = 0;	// NULL: same file as before
	virtual void	Close() = 0;
	virtual bool	HasWorld() const = 0;				// a map is loaded

	virtual int		GetTime() const = 0;				// tenths of a millisecond
	virtual void	SetTime( int nTime ) = 0;
	virtual bool	IsPlaying() const = 0;
	virtual void	Play( bool bPlay ) = 0;
	virtual void	Changed() = 0;						// call after editing the session

	virtual bool	AddModel( const char *pszModel, const Vector &origin, const QAngle &angles ) = 0;

	virtual bool	IsRendering() const = 0;
	virtual bool	StartRender( const char *pszFolder, int nWidth, int nHeight, float flFps, int nSamples, float flShutter ) = 0;
	virtual void	StopRender() = 0;

	virtual void	SetStatus( PRINTF_FORMAT_STRING const char *pszFormat, ... ) = 0;
	virtual const char *Status() const = 0;

	// Where a control is in the world, and what it is relative to. False for sliders and hidden things.
	virtual bool	ControlWorld( const sfm::Control &c, sfm::Transform &parent, sfm::Transform &world ) = 0;

	struct Bone_t { int parent; Vector pos; std::string name; };
	virtual bool	ModelBones( const sfm::DmxElement *pModel, std::vector<Bone_t> &bones ) = 0;
	virtual bool	ModelBounds( const sfm::DmxElement *pModel, Vector &mins, Vector &maxs ) = 0;	// in the world
};

CSFMClient *SFM();

//-----------------------------------------------------------------------------
// What is being edited and how
//-----------------------------------------------------------------------------
enum SFMMode_t { MODE_CLIP, MODE_MOTION, MODE_GRAPH };
enum SFMTool_t { TOOL_SELECT, TOOL_MOVE, TOOL_ROTATE, TOOL_SCREEN };
enum SFMCamera_t { CAMERA_WORK, CAMERA_SHOT, CAMERA_OTHER };

struct SFMViewport_t
{
	SFMCamera_t		mode;
	std::string		camera;			// name, for CAMERA_OTHER
	Vector			workOrigin;
	QAngle			workAngles;
	float			workFov;
	bool			visible;
	int				x, y, w, h;		// the picture, set by the viewport window
};

class CSFMEditor
{
public:
	CSFMEditor();

	SFMMode_t			mode;
	SFMTool_t			tool;
	SFMViewport_t		viewports[ SFM_MAX_VIEWS ];
	bool				snapFrames;
	bool				showBones;
	float				fps;
	bool				hasSelection;		// a time selection has been made
	sfm::TimeSelection	selection;
	float				balance;			// -1 only left ... 1 only right

	int					Shot() const;		// the one under the playhead, -1 if there is none
	const std::vector<sfm::AnimSet> &AnimSets();
	const sfm::AnimSet	*SelectedSet();
	const std::vector<sfm::Control> &Controls();	// everything selected
	const sfm::Control	*Focus();			// the one the manipulator works on
	int					SelectionRevision() const { return m_nSelection; }

	void				SelectNothing();
	void				SelectSet( sfm::DmxElement *pSet );
	void				SelectGroup( sfm::DmxElement *pSet, const sfm::ControlGroup &group );
	void				SelectControl( sfm::DmxElement *pSet, const sfm::Control &c );
	bool				SelectByTarget( const sfm::DmxElement *pTarget, const char *pszControl );
	void				Reset();

	sfm::TimeSelection	EffectiveSelection() const;	// what an edit applies to in this mode
	int					Snap( int nTime ) const;
	int					FrameTime() const	{ return (int)( sfm::TIME_UNITS_PER_SECOND / fps + 0.5f ); }

	// Edits in the way the current mode does them
	bool				SetSlider( const sfm::Control &c, const float *pLeftRight );
	bool				SetTransform( const sfm::Control &c, const sfm::Transform &local );
	void				ApplyPreset( int nPreset, float flAmount );

	bool				GetViewportCamera( int nViewport, SFMView_t &view );
	sfm::DmxElement		*ViewportCamera( int nViewport );	// NULL for the work camera
	// Moves whatever the viewport looks through
	void				MoveViewportCamera( int nViewport, const Vector &origin, const QAngle &angles );

private:
	static void			Collect( const sfm::ControlGroup &g, std::vector<sfm::Control> &out );

	std::vector<sfm::AnimSet>	m_Sets;
	int							m_nSetsRevision, m_nSetsShot;
	std::string					m_SelectedSet;
	std::vector<std::string>	m_SelectedControls;
	std::vector<sfm::Control>	m_Controls;
	int							m_nControlsRevision;
	int							m_nSelection;
};

CSFMEditor *SFMEd();

// Projects between a view and the world
struct SFMProjection_t
{
	explicit SFMProjection_t( const SFMView_t &v );
	bool	ToScreen( const Vector &world, float &x, float &y ) const;	// false behind the camera
	void	ToRay( float x, float y, Vector &start, Vector &dir ) const;
	float	PixelsPerUnit( const Vector &at ) const;

	SFMView_t	view;
	Vector		forward, right, up;
	float		tanX, tanY;
};

#endif // SFM_CLIENT_H
