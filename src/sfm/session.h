//========= Custom Source Filmmaker ============//
//
// Purpose: Plays an SFM session: given a time, works out which shot is active and
//          what its camera, models, bones, flexes and lights look like.
//          No engine dependencies; the game client turns the result into pixels.
//
//==============================================//
#ifndef SFM_SESSION_H
#define SFM_SESSION_H

#include "dmx.h"

#include <map>
#include <utility>

namespace sfm
{

// All times are in tenths of a millisecond, like DmeTime_t
enum { TIME_UNITS_PER_SECOND = 10000 };

inline int SecondsToTime( double fl )	{ return (int)( fl < 0 ? fl * 10000.0 - 0.5 : fl * 10000.0 + 0.5 ); }
inline double TimeToSeconds( int t )	{ return t / 10000.0; }

struct Vec3
{
	float x, y, z;
	Vec3() : x( 0 ), y( 0 ), z( 0 ) {}
	Vec3( float X, float Y, float Z ) : x( X ), y( Y ), z( Z ) {}
};

struct Quat
{
	float x, y, z, w;
	Quat() : x( 0 ), y( 0 ), z( 0 ), w( 1 ) {}
	Quat( float X, float Y, float Z, float W ) : x( X ), y( Y ), z( Z ), w( W ) {}
};

struct Transform
{
	Vec3 pos;
	Quat rot;
};

// Rotation in degrees around x (roll), y (pitch) and z (yaw), as the graph editor shows it
Vec3		QuatToEuler( const Quat &q );
Quat		EulerToQuat( const Vec3 &e );

Quat		QuatMul( const Quat &a, const Quat &b );
Vec3		QuatRotate( const Quat &q, const Vec3 &v );
Quat		QuatSlerp( const Quat &a, const Quat &b, float t );
Transform	Concat( const Transform &parent, const Transform &local );
Transform	Inverse( const Transform &t );

struct BoneState
{
	std::string	name;			// empty when the session doesn't say
	Transform	local;			// relative to the parent bone
};

struct ModelState
{
	DmxElement	*element;
	std::string	modelName;
	bool		visible;
	int			skin, body, sequence;
	bool		proceduralBones;	// let the game run jigglebones and helper bones
	bool		hasViewTarget;
	Vec3		viewTarget;			// what the eyes look at, in the world
	Transform	world;
	std::vector<BoneState> bones;							// by model bone index
	std::vector< std::pair<std::string, float> > flexes;	// flex controller name, weight 0..1
};

struct LightState
{
	DmxElement	*element;
	bool		visible;
	Transform	world;			// shines along +X, like every other Source view
	float		color[3];		// 0..1, before intensity
	float		intensity;
	float		horizontalFov, verticalFov;
	float		minDistance, maxDistance;
	float		constantAtten, linearAtten, quadraticAtten;
	bool		castsShadows;
	float		shadowDepthBias, shadowSlopeBias, shadowFilterSize, shadowAtten;
	std::string	texture;
};

struct CameraState
{
	DmxElement	*element;
	bool		valid;
	Transform	world;
	float		fov;
	float		zNear, zFar;
};

struct SoundCue
{
	int			start, end;		// session time
	int			offset;			// where in the sample it starts, same units
	std::string	sample;
	float		volume;
	int			pitch;
};

//--------------------------------------------------------------------------
// Animation sets: what the user sees as "an object that can be animated"
//--------------------------------------------------------------------------
struct Control
{
	DmxElement	*element;
	std::string	name;
	bool		isTransform;	// otherwise a slider going from 0 to 1
	bool		stereo;			// separate left and right values
};

struct ControlGroup
{
	std::string					name;
	std::vector<Control>		controls;
	std::vector<ControlGroup>	children;
};

struct AnimSet
{
	DmxElement		*element;
	DmxElement		*target;	// the model, camera or light, may be NULL
	std::string		name;
	ControlGroup	root;
};

// One line in the graph editor
struct Curve
{
	std::string	name;
	DmxElement	*channel;
	int			component;		// index into the value; for rotations 0-2 = x, y, z in degrees
	bool		isRotation;
};

struct CurveKey
{
	int			time;			// session time
	float		value;
	int			mode;			// CurveMode
};

enum CurveMode { CURVEMODE_LINEAR, CURVEMODE_SPLINE, CURVEMODE_STEP };

// The motion editor's time selection: full strength between holdIn and holdOut, fading out to both ends
struct TimeSelection
{
	int		falloffIn, holdIn, holdOut, falloffOut;		// session time
	float	Weight( int nTime ) const;
};

enum Preset
{
	PRESET_DEFAULT, PRESET_ZERO, PRESET_HALF, PRESET_ONE,	// constant values
	PRESET_PLAYHEAD, PRESET_IN, PRESET_OUT,					// the value at that moment
	PRESET_SMOOTH, PRESET_JITTER,
	PRESET_COUNT
};
const char *PresetName( int nPreset );

struct FlexInfo
{
	std::string	name;			// "left_"/"right_" pairs become one stereo control
	std::string	group;
	float		restValue;		// 0..1
};

struct Shot
{
	DmxElement	*clip;
	std::string	name, mapName;
	int			start, duration;	// session time
};

class ExpressionProgram;

class Session
{
public:
	Session();
	~Session();

	DmxDocument	doc;

	// Call after loading or creating the document, and again after adding or removing
	// elements (shots, models, channels). Returns false and sets doc.error if this isn't a session.
	bool		Attach();

	int			Duration() const { return m_duration; }
	const std::vector<Shot> &Shots() const { return m_shots; }
	const std::vector<SoundCue> &Sounds() const { return m_sounds; }
	int			ShotAt( int nTime ) const;		// -1 between shots

	// Where an object of the active shot is, as of the last Evaluate()
	bool		WorldTransform( const DmxElement *pDag, Transform &world ) const;

	// Runs all animation for this moment and refreshes everything below.
	void		Evaluate( int nTime );

	int			ActiveShot() const { return m_active; }
	const CameraState &Camera() const { return m_camera; }
	const std::vector<ModelState> &Models() const { return m_models; }
	const std::vector<LightState> &Lights() const { return m_lights; }

	// Things in the current shots that this version cannot play, by type, for telling the user.
	const std::map<std::string, int> &Unsupported() const { return m_unsupported; }

	// Authoring. Everything written here uses SFM's own element layout.
	// These call Attach() themselves.
	//--------------------------------------------------------------------------
	void		CreateNew( const std::string &name, const std::string &mapName, int nDuration );
	int			AddShot( const std::string &name, const std::string &mapName, int nDuration );
	bool		SplitShot( int nShot, int nTime );
	bool		RemoveShot( int nShot );
	bool		SetShotDuration( int nShot, int nDuration );		// later shots move along

	// Each of these also makes the animation set, and returns the object
	DmxElement	*AddModel( int nShot, const std::string &modelName, const std::vector<BoneState> &bones,
					const std::vector<FlexInfo> &flexes = std::vector<FlexInfo>() );
	DmxElement	*AddLight( int nShot, const std::string &name );
	DmxElement	*AddCamera( int nShot, const std::string &name );
	bool		RemoveAnimSet( int nShot, DmxElement *pAnimSet );	// and its object

	std::vector<AnimSet> AnimSets( int nShot ) const;
	std::vector<DmxElement *> Cameras( int nShot ) const;
	bool		SetShotCamera( int nShot, DmxElement *pCamera );

	//--------------------------------------------------------------------------
	// Editing. Times are session times and have to be inside the given shot.
	//--------------------------------------------------------------------------
	bool		KeyCamera( int nShot, int nTime, const Transform &t, float flFov );
	bool		KeyTransform( int nShot, DmxElement *pTransform, int nTime, const Transform &t );
	bool		KeyFloat( int nShot, DmxElement *pTarget, const char *pszAttr, int nTime, float fl );

	// Controls at the time of the last Evaluate(). nSide: 0 both (or left), 1 right.
	float		ControlValue( const Control &c, int nSide = 0 ) const;
	Transform	ControlTransform( const Control &c ) const;
	bool		KeyControl( int nShot, const Control &c, int nTime, const float *pLeftRight );
	bool		KeyControl( int nShot, const Control &c, int nTime, const Transform &t );

	// Motion editing: pushes the value towards a preset or by an offset, as strongly as the selection says
	bool		ApplyPreset( int nShot, const Control &c, const TimeSelection &sel, int nPreset, int nPlayhead, float flAmount );
	bool		SetControl( int nShot, const Control &c, const TimeSelection &sel, const float *pLeftRight, int nPlayhead );
	bool		SetControl( int nShot, const Control &c, const TimeSelection &sel, const Transform &t, int nPlayhead );

	// Graph editing
	std::vector<Curve>	Curves( int nShot, const Control &c );
	std::vector<CurveKey> Keys( int nShot, const Curve &c ) const;
	float		CurveValue( int nShot, const Curve &c, int nTime ) const;
	int			AddKey( int nShot, const Curve &c, int nTime );						// keeps the shape, returns the index
	int			MoveKey( int nShot, const Curve &c, int nKey, int nTime, float flValue );	// returns the new index
	bool		RemoveKey( int nShot, const Curve &c, int nKey );
	bool		SetKeyMode( int nShot, const Curve &c, int nKey, int nMode );

	// Everything between Begin and End is undone in one go. May be nested.
	void		BeginUndo( const char *pszName );
	void		EndUndo();
	void		RevertUndo();		// takes back what happened since Begin, which stays open. For dragging.
	bool		Undo();
	bool		Redo();
	const char	*UndoName() const	{ return m_undo.empty() ? "" : m_undo.back().name.c_str(); }
	const char	*RedoName() const	{ return m_redo.empty() ? "" : m_redo.back().name.c_str(); }
	void		ClearUndo()			{ m_undo.clear(); m_redo.clear(); m_undoDepth = 0; }

	// For edits made directly to elements: call before changing the attribute
	void		Touch( DmxAttr *pAttr );

	int			Revision() const	{ return m_revision; }		// changes with every edit

private:
	Session( const Session & );
	Session &operator=( const Session & );

	struct Playback;
	struct Operator;
	struct ShotProgram;

	void		BuildProgram( int nShot );
	void		RunOperator( const Operator &op );
	void		GatherScene( const DmxElement *pDag, const Transform &parent, bool bVisible, int nDepth );
	void		GatherModel( DmxElement *e, const Transform &world, bool bVisible );
	void		NoteUnsupported( const std::string &what ) { ++m_unsupported[ what ]; }
	void		AddSounds( DmxElement *pTrackGroup, const DmxElement *pShot, int nStart, int nEnd );
	struct UndoEntry { std::string name; std::vector< std::pair<DmxAttr *, DmxAttr> > attrs; };
	struct LogRef { DmxElement *layer; DmxAttr *times, *values, *curves; };

	static void	Swap( UndoEntry &e );
	void		TouchElement( DmxElement *e );
	void		Append( DmxElement *e, const char *pszAttr, DmxElement *pChild );
	DmxElement	*ClipOf( int nShot, const DmxElement *pChannel ) const;
	int			ToLogTime( int nShot, const DmxElement *pChannel, int nTime ) const;
	int			FromLogTime( int nShot, const DmxElement *pChannel, int nTime ) const;
	bool		GetLog( const DmxElement *pChannel, LogRef &log ) const;
	void		TouchLog( LogRef &log );
	int			InsertKey( LogRef &log, int nLogTime );
	DmxElement	*ControlChannel( int nShot, const Control &c, int nPart ) const;
	bool		Paint( int nShot, DmxElement *pChannel, const TimeSelection &sel, const std::vector<float> &target, float flAmount, bool bOffset, int nPlayhead );
	bool		Filter( int nShot, DmxElement *pChannel, const TimeSelection &sel, int nPreset, float flAmount );
	DmxElement	*CreateAnimSet( int nShot, const std::string &name, const char *pszTargetAttr, DmxElement *pTarget );
	void		AddTransformControl( int nShot, DmxElement *pGroup, DmxElement *pSet, const std::string &name, DmxElement *pTransform );
	void		AddValueControl( int nShot, DmxElement *pGroup, DmxElement *pSet, const std::string &name, float flDefault,
					DmxElement *pLeft, const char *pszAttr, DmxElement *pRight );
	void		AddScaledControl( int nShot, DmxElement *pGroup, DmxElement *pSet, const std::string &name, DmxElement *pTarget,
					const char *pszAttr, float flLow, float flHigh );
	DmxElement	*FindOrCreateChannel( int nShot, DmxElement *pTarget, const char *pszAttr, int nBaseType, const std::string &clipName );
	bool		SetKey( int nShot, DmxElement *pTarget, const char *pszAttr, int nBaseType, int nTime, const float *pValue );

	std::vector<Shot>			m_shots;
	std::vector<ShotProgram *>	m_programs;
	std::vector<SoundCue>		m_sounds;
	std::vector<ModelState>		m_models;
	std::vector<LightState>		m_lights;
	CameraState					m_camera;
	std::map<std::string, int>	m_unsupported;
	int							m_duration;
	int							m_active;
	std::vector<UndoEntry>		m_undo, m_redo;
	std::map<DmxAttr *, bool>	m_touched;
	int							m_undoDepth;
	int							m_revision;
	mutable std::map<const DmxElement *, DmxElement *> m_clips;		// channel -> clip, filled when needed
	mutable int					m_clipsShot;
};

//--------------------------------------------------------------------------
// Expressions of DmeExpressionOperator, e.g. "lerp(value, lo, hi)"
//--------------------------------------------------------------------------
class ExpressionProgram
{
public:
	ExpressionProgram() : m_ok( false ) {}

	// Variables are resolved against pElement's attributes. False if the expression can't be understood.
	bool	Compile( const std::string &expr, DmxElement *pElement );
	float	Run() const;
	const std::vector<const DmxAttr *> &Inputs() const { return m_inputs; }

private:
	struct Node
	{
		int				op;
		float			value;
		const DmxAttr	*attr;
		int				a[5];
		Node() : op( 0 ), value( 0 ), attr( NULL ) { a[0] = a[1] = a[2] = a[3] = a[4] = -1; }
	};

	int		Parse( int nLevel, int nDepth );
	int		ParseUnary( int nDepth );
	int		ParsePrimary( int nDepth );
	void	Skip();
	bool	Accept( const char *psz );
	int		Add( const Node &n );
	float	Eval( int i ) const;

	std::vector<Node>				m_nodes;
	std::vector<const DmxAttr *>	m_inputs;
	const char						*m_p;
	DmxElement						*m_element;
	int								m_root;
	bool							m_ok;
};

} // namespace sfm

#endif // SFM_SESSION_H
