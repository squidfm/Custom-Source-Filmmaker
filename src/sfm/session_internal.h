//========= Custom Source Filmmaker ============//
//
// Purpose: Shared between the session's source files, not for use outside src/sfm.
//
//==============================================//
#ifndef SFM_SESSION_INTERNAL_H
#define SFM_SESSION_INTERNAL_H

#include "session.h"
#include <math.h>

namespace sfm
{

enum { CHANNEL_OFF, CHANNEL_PASS, CHANNEL_RECORD, CHANNEL_PLAY };

// Curve ids from public/interpolatortypes.h
enum { CURVE_DEFAULT = 0, CURVE_CATMULL_NX = 1, CURVE_EASE_IN = 2, CURVE_EASE_OUT = 3, CURVE_EASE_INOUT = 4,
	CURVE_LINEAR = 6, CURVE_HOLD = 15 };

inline bool IsType( const DmxElement *e, const char *psz ) { return e && e->type == psz; }

// Value of a log at a time, for the types made of floats. Needs at least one key; curves may be NULL.
void		SampleFloats( const DmxAttr *times, const DmxAttr *values, const DmxAttr *curves, int t, float *pOut );
Transform	ReadTransform( const DmxElement *e );
Quat		Normalized( const Quat &q );

//-----------------------------------------------------------------------------
// Time frames. Clips map their parent's time to their own.
//-----------------------------------------------------------------------------
struct TimeFrame
{
	int		start, duration, offset;
	float	scale;

	explicit TimeFrame( const DmxElement *pClip ) : start( 0 ), duration( 0 ), offset( 0 ), scale( 1.0f )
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

} // namespace sfm

#endif // SFM_SESSION_INTERNAL_H
