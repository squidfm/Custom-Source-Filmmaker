//========= Custom Source Filmmaker ============//
//
// Purpose: Shared between the session's source files, not for use outside src/sfm.
//
//==============================================//
#ifndef SFM_SESSION_INTERNAL_H
#define SFM_SESSION_INTERNAL_H

#include "session.h"
#include <math.h>
#include <algorithm>
#include <memory>

namespace sfm
{

enum { CHANNEL_OFF, CHANNEL_PASS, CHANNEL_RECORD, CHANNEL_PLAY };

// Curve ids from public/interpolatortypes.h
enum { CURVE_DEFAULT = 0, CURVE_CATMULL_NX = 1, CURVE_EASE_IN = 2, CURVE_EASE_OUT = 3, CURVE_EASE_INOUT = 4,
	CURVE_LINEAR = 6, CURVE_HOLD = 15 };

inline bool IsType( const DmxElement *e, const char *psz ) { return e && e->type == psz; }

// Value of a log at a time, for the types made of floats. Needs at least one key; curves may be NULL.
void		SampleFloats( const DmxAttr *times, const DmxAttr *values, const DmxAttr *curves, int t, float *pOut );
Quat		Normalized( const Quat &q );

//-----------------------------------------------------------------------------
// Time frames. Clips map their parent's time to their own.
//-----------------------------------------------------------------------------
struct TimeFrame
{
	int		start, duration, offset;
	float	scale;

	explicit TimeFrame( const DmxElement *pClip = NULL ) : start( 0 ), duration( 0 ), offset( 0 ), scale( 1.0f )
	{
		const DmxElement *tf = pClip ? pClip->Elem( "timeFrame" ) : NULL;
		if ( tf )
		{
			start = tf->Int( "start" );
			duration = tf->Int( "duration" );
			offset = tf->Int( "offset" );
			scale = tf->Float( "scale", 1.0f );
		}
	}

	int ToChild( int t ) const
	{
		return (int)floor( (double)( t - start ) * scale + 0.5 ) + offset;
	}

	int FromChild( int t ) const
	{
		return scale != 0.0f ? (int)floor( (double)( t - offset ) / scale + 0.5 ) + start : start;
	}
};

inline DmxElement *CreateTimeFrame( DmxDocument &doc, int nStart, int nDuration )
{
	DmxElement *tf = doc.Create( "DmeTimeFrame", "unnamed" );
	tf->SetTime( "start", nStart );
	tf->SetTime( "duration", nDuration );
	tf->SetTime( "offset", 0 );
	tf->SetFloat( "scale", 1.0f );
	return tf;
}

struct AttrRef
{
	DmxAttr	*attr;
	int		index;
	AttrRef() : attr( NULL ), index( 0 ) {}
	AttrRef( DmxAttr *a, int i ) : attr( a ), index( i ) {}
};

struct Session::Operator
{
	ExpressionProgram	expr;		// only for expression operators
	bool				isExpr, pack;
	AttrRef				from;		// for connections and pass-through channels
	std::vector<AttrRef> to;
	std::vector<const DmxAttr *> inputs;
	std::shared_ptr<Constraint> constraint;
	Operator() : isExpr( false ), pack( false ) {}
};

AttrRef		Resolve( DmxElement *e, const std::string &attr, int nIndex );
std::string	BoneName( const std::string &s );

DmxElement	*CreateTransform( DmxDocument &doc, const std::string &name, const Transform &t );
DmxElement	*CreateDag( DmxDocument &doc, const char *pszType, const std::string &name, const Transform &t );
DmxElement	*CreateControlGroup( DmxDocument &doc, const std::string &name );
void		RemoveFromTree( Session &s, DmxElement *pDag, const DmxElement *e, int nDepth );
inline void	Erase( std::vector<DmxElement *> &list, const DmxElement *e ) { list.erase( std::remove( list.begin(), list.end(), e ), list.end() ); }
std::string	Lower( std::string s );

inline Vec3	operator+( const Vec3 &a, const Vec3 &b )	{ return Vec3( a.x + b.x, a.y + b.y, a.z + b.z ); }
inline Vec3	operator-( const Vec3 &a, const Vec3 &b )	{ return Vec3( a.x - b.x, a.y - b.y, a.z - b.z ); }
inline Vec3	operator*( const Vec3 &a, float f )			{ return Vec3( a.x * f, a.y * f, a.z * f ); }
inline float Dot( const Vec3 &a, const Vec3 &b )		{ return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3	Cross( const Vec3 &a, const Vec3 &b )		{ return Vec3( a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x ); }
inline float Length( const Vec3 &a )					{ return sqrtf( Dot( a, a ) ); }
inline Quat	Conjugate( const Quat &q )					{ return Quat( -q.x, -q.y, -q.z, q.w ); }

} // namespace sfm

#endif // SFM_SESSION_INTERNAL_H
