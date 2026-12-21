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

Quat		QuatMul( const Quat &a, const Quat &b );
Vec3		QuatRotate( const Quat &q, const Vec3 &v );
Quat		QuatSlerp( const Quat &a, const Quat &b, float t );
Transform	Concat( const Transform &parent, const Transform &local );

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

	// Runs all animation for this moment and refreshes everything below.
	void		Evaluate( int nTime );

	int			ActiveShot() const { return m_active; }
	const CameraState &Camera() const { return m_camera; }
	const std::vector<ModelState> &Models() const { return m_models; }
	const std::vector<LightState> &Lights() const { return m_lights; }

	// Things in the current shots that this version cannot play, by type, for telling the user.
	const std::map<std::string, int> &Unsupported() const { return m_unsupported; }

	//--------------------------------------------------------------------------
	// Authoring. Everything written here uses SFM's own element layout.
	// These call Attach() themselves.
	//--------------------------------------------------------------------------
	void		CreateNew( const std::string &name, const std::string &mapName, int nDuration );
	int			AddShot( const std::string &name, const std::string &mapName, int nDuration );
	DmxElement	*AddModel( int nShot, const std::string &modelName, const std::vector<BoneState> &bones );
	DmxElement	*AddLight( int nShot, const std::string &name );

	// Keyframes are placed at a session time inside the given shot
	bool		KeyCamera( int nShot, int nTime, const Transform &t, float flFov );
	bool		KeyTransform( int nShot, DmxElement *pTransform, int nTime, const Transform &t );
	bool		KeyFloat( int nShot, DmxElement *pTarget, const char *pszAttr, int nTime, float fl );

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
	DmxElement	*FindOrCreateChannel( int nShot, DmxElement *pTarget, const char *pszAttr, int nBaseType );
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
