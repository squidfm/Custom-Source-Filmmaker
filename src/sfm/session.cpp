//========= Custom Source Filmmaker ============//
//
// Purpose: Session playback and authoring. See session.h
//
//==============================================//
#include "session.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <set>

namespace sfm
{

//-----------------------------------------------------------------------------
// Math
//-----------------------------------------------------------------------------
Quat QuatMul( const Quat &a, const Quat &b )
{
	return Quat(
		a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
		a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
		a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
		a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z );
}

Vec3 QuatRotate( const Quat &q, const Vec3 &v )
{
	// v + 2w(q x v) + 2(q x (q x v))
	float tx = 2.0f * ( q.y * v.z - q.z * v.y );
	float ty = 2.0f * ( q.z * v.x - q.x * v.z );
	float tz = 2.0f * ( q.x * v.y - q.y * v.x );
	return Vec3(
		v.x + q.w * tx + q.y * tz - q.z * ty,
		v.y + q.w * ty + q.z * tx - q.x * tz,
		v.z + q.w * tz + q.x * ty - q.y * tx );
}

static Quat Normalized( const Quat &q )
{
	float l = sqrtf( q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w );
	if ( !( l > 1e-12f ) )
		return Quat();
	return Quat( q.x / l, q.y / l, q.z / l, q.w / l );
}

Quat QuatSlerp( const Quat &a, const Quat &bIn, float t )
{
	Quat b = bIn;
	float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
	if ( d < 0.0f )		// take the short way round
	{
		d = -d;
		b = Quat( -b.x, -b.y, -b.z, -b.w );
	}
	float sa = 1.0f - t, sb = t;
	if ( d < 0.9995f )
	{
		float om = acosf( d ), so = sinf( om );
		sa = sinf( ( 1.0f - t ) * om ) / so;
		sb = sinf( t * om ) / so;
	}
	return Normalized( Quat( sa * a.x + sb * b.x, sa * a.y + sb * b.y, sa * a.z + sb * b.z, sa * a.w + sb * b.w ) );
}

Transform Concat( const Transform &p, const Transform &l )
{
	Transform r;
	Vec3 v = QuatRotate( p.rot, l.pos );
	r.pos = Vec3( p.pos.x + v.x, p.pos.y + v.y, p.pos.z + v.z );
	r.rot = Normalized( QuatMul( p.rot, l.rot ) );
	return r;
}

static Transform ReadTransform( const DmxElement *e )
{
	Transform t;
	if ( e )
	{
		float v[4];
		if ( e->Vec( "position", v, 3 ) )
			t.pos = Vec3( v[0], v[1], v[2] );
		if ( e->Vec( "orientation", v, 4 ) )
			t.rot = Normalized( Quat( v[0], v[1], v[2], v[3] ) );
	}
	return t;
}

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
		double fl = (double)( t - start ) * scale;
		return (int)floor( fl + 0.5 ) + offset;
	}
};

static DmxElement *CreateTimeFrame( DmxDocument &doc, int nStart, int nDuration )
{
	DmxElement *tf = doc.Create( "DmeTimeFrame", "unnamed" );
	tf->SetTime( "start", nStart );
	tf->SetTime( "duration", nDuration );
	tf->SetTime( "offset", 0 );
	tf->SetFloat( "scale", 1.0f );
	return tf;
}

//-----------------------------------------------------------------------------
// Compiled animation of one shot
//-----------------------------------------------------------------------------
enum { CHANNEL_OFF, CHANNEL_PASS, CHANNEL_RECORD, CHANNEL_PLAY };

struct Session::Playback		// a channel playing its log
{
	TimeFrame		clip;		// channels clip, maps shot time to log time
	const DmxAttr	*times;
	const DmxAttr	*values;
	const DmxAttr	*curves;	// may be NULL: linear
	const DmxAttr	*fallback;	// value to use when there are no keys, may be NULL
	DmxAttr			*to;
	int				toIndex;

	Playback() : clip( NULL ), times( NULL ), values( NULL ), curves( NULL ), fallback( NULL ), to( NULL ), toIndex( 0 ) {}
	void Run( int nShotTime ) const;
};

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
	bool				isExpr;
	AttrRef				from;		// for connections and pass-through channels
	std::vector<AttrRef> to;
	std::vector<const DmxAttr *> inputs;
	Operator() : isExpr( false ) {}
};

struct Session::ShotProgram
{
	std::vector<Playback>	playbacks;
	std::vector<Operator>	operators;	// in the order they have to run
};

static void CopyValue( const DmxAttr *pFrom, int nFrom, DmxAttr *pTo, int nTo )
{
	int nBase = pFrom->BaseType(), nToBase = pTo->BaseType();
	if ( nFrom < 0 || nTo < 0 || nFrom >= pFrom->Count() )
		return;
	if ( nTo >= pTo->Count() )
		return;

	int nComp = DmxAttr::Components( nBase );
	if ( nBase == nToBase )
	{
		if ( nBase == DMX_ELEMENT )
			pTo->elems[nTo] = pFrom->elems[nFrom];
		else if ( nBase == DMX_STRING || nBase == DMX_BINARY )
			pTo->strings[nTo] = pFrom->strings[nFrom];
		else if ( DmxAttr::UsesFloats( nBase ) )
			std::copy( &pFrom->floats[ nFrom * nComp ], &pFrom->floats[ nFrom * nComp ] + nComp, &pTo->floats[ nTo * nComp ] );
		else
			std::copy( &pFrom->ints[ nFrom * nComp ], &pFrom->ints[ nFrom * nComp ] + nComp, &pTo->ints[ nTo * nComp ] );
		return;
	}

	// number to number
	if ( nComp == 1 && DmxAttr::Components( nToBase ) == 1 )
	{
		float fl = nBase == DMX_FLOAT ? pFrom->floats[nFrom] : (float)pFrom->ints[nFrom];
		if ( nToBase == DMX_FLOAT )
			pTo->floats[nTo] = fl;
		else
			pTo->ints[nTo] = nToBase == DMX_BOOL ? fl != 0.0f : (int)fl;
	}
}

// Curve ids from public/interpolatortypes.h
enum { CURVE_DEFAULT = 0, CURVE_CATMULL_NX = 1, CURVE_EASE_IN = 2, CURVE_EASE_OUT = 3, CURVE_EASE_INOUT = 4,
	CURVE_LINEAR = 6, CURVE_HOLD = 15 };

void Session::Playback::Run( int nShotTime ) const
{
	int nKeys = std::min( (int)times->ints.size(), values->Count() );
	if ( nKeys <= 0 )
	{
		if ( fallback )
			CopyValue( fallback, 0, to, toIndex );
		return;
	}

	int t = clip.ToChild( nShotTime );
	const int32_t *pTimes = &times->ints[0];
	int hi = (int)( std::upper_bound( pTimes, pTimes + nKeys, t ) - pTimes );
	if ( hi == 0 )
	{
		CopyValue( values, 0, to, toIndex );
		return;
	}
	int lo = hi - 1;
	int nBase = values->BaseType();
	if ( hi >= nKeys || pTimes[lo] == t || !( DmxAttr::UsesFloats( nBase ) || nBase == DMX_COLOR ) )
	{
		CopyValue( values, lo, to, toIndex );	// past the end, exactly on a key, or a type that steps
		return;
	}
	if ( to->BaseType() != nBase || toIndex < 0 || toIndex >= to->Count() )
		return;

	float f = (float)( (double)( t - pTimes[lo] ) / ( (double)pTimes[hi] - pTimes[lo] ) );
	int nCurve = CURVE_LINEAR;
	if ( curves && hi < (int)curves->ints.size() )
	{
		nCurve = curves->ints[lo] & 0xff;		// how the curve leaves the left key
		int nInto = ( curves->ints[hi] >> 8 ) & 0xff;
		if ( nCurve == CURVE_EASE_OUT && nInto == CURVE_EASE_IN )
			nCurve = CURVE_EASE_INOUT;
	}
	if ( nCurve == CURVE_HOLD )
		f = 0.0f;
	else if ( nCurve == CURVE_EASE_IN )
		f = sinf( f * 1.57079632679f );
	else if ( nCurve == CURVE_EASE_OUT )
		f = 1.0f - sinf( ( 1.0f - f ) * 1.57079632679f );
	else if ( nCurve == CURVE_EASE_INOUT )
		f = f * f * ( 3.0f - 2.0f * f );

	int nComp = DmxAttr::Components( nBase );
	if ( nBase == DMX_COLOR )
	{
		for ( int i = 0; i < nComp; ++i )
		{
			float a = (float)values->ints[ lo * nComp + i ], b = (float)values->ints[ hi * nComp + i ];
			to->ints[ toIndex * nComp + i ] = (int)( a + ( b - a ) * f + 0.5f );
		}
		return;
	}

	const float *a = &values->floats[ lo * nComp ];
	const float *b = &values->floats[ hi * nComp ];
	float *pOut = &to->floats[ toIndex * nComp ];
	if ( nBase == DMX_QUATERNION )
	{
		Quat q = QuatSlerp( Quat( a[0], a[1], a[2], a[3] ), Quat( b[0], b[1], b[2], b[3] ), f );
		pOut[0] = q.x; pOut[1] = q.y; pOut[2] = q.z; pOut[3] = q.w;
		return;
	}
	if ( nCurve == CURVE_DEFAULT || nCurve == CURVE_CATMULL_NX )
	{
		// Catmull-Rom through the neighbouring keys, with tangents scaled for uneven spacing
		int p = lo > 0 ? lo - 1 : lo, n = hi + 1 < nKeys ? hi + 1 : hi;
		const float *pp = &values->floats[ p * nComp ];
		const float *pn = &values->floats[ n * nComp ];
		float dt = (float)( pTimes[hi] - pTimes[lo] );
		float f2 = f * f, f3 = f2 * f;
		for ( int i = 0; i < nComp; ++i )
		{
			float m0 = ( b[i] - pp[i] ) * dt / (float)( pTimes[hi] - pTimes[p] );
			float m1 = ( pn[i] - a[i] ) * dt / (float)( pTimes[n] - pTimes[lo] );
			pOut[i] = ( 2 * f3 - 3 * f2 + 1 ) * a[i] + ( f3 - 2 * f2 + f ) * m0 + ( 3 * f2 - 2 * f3 ) * b[i] + ( f3 - f2 ) * m1;
		}
		return;
	}
	for ( int i = 0; i < nComp; ++i )
		pOut[i] = a[i] + ( b[i] - a[i] ) * f;
}

//-----------------------------------------------------------------------------
// Session
//-----------------------------------------------------------------------------
Session::Session() : m_duration( 0 ), m_active( -1 )
{
	m_camera = CameraState();
	m_camera.fov = 75.0f;
}

Session::~Session()
{
	for ( size_t i = 0; i < m_programs.size(); ++i )
		delete m_programs[i];
}

static bool IsType( const DmxElement *e, const char *psz ) { return e && e->type == psz; }

bool Session::Attach()
{
	for ( size_t i = 0; i < m_programs.size(); ++i )
		delete m_programs[i];
	m_programs.clear();
	m_shots.clear();
	m_sounds.clear();
	m_models.clear();
	m_lights.clear();
	m_unsupported.clear();
	m_duration = 0;
	m_active = -1;
	m_camera.valid = false;

	DmxElement *pMovie = doc.root ? doc.root->Elem( "activeClip" ) : NULL;
	if ( !IsType( pMovie, "DmeFilmClip" ) )
	{
		doc.error = "this DMX file is not an SFM session (it has no active film clip)";
		return false;
	}

	TimeFrame movie( pMovie );
	m_duration = movie.duration;

	const DmxElement *pFilm = pMovie->Elem( "subClipTrackGroup" );
	if ( pFilm )
	{
		const std::vector<DmxElement *> &tracks = pFilm->Elems( "tracks" );
		for ( size_t t = 0; t < tracks.size(); ++t )
		{
			if ( !tracks[t] || tracks[t]->Bool( "mute" ) )
				continue;
			const std::vector<DmxElement *> &clips = tracks[t]->Elems( "children" );
			for ( size_t c = 0; c < clips.size(); ++c )
			{
				if ( !IsType( clips[c], "DmeFilmClip" ) || clips[c]->Bool( "mute" ) )
					continue;
				TimeFrame tf( clips[c] );
				Shot s;
				s.clip = clips[c];
				s.name = clips[c]->name;
				s.mapName = clips[c]->Str( "mapname" );
				if ( s.mapName.empty() )
					s.mapName = pMovie->Str( "mapname" );
				s.start = tf.start;
				s.duration = tf.duration;
				m_shots.push_back( s );
			}
		}
	}
	std::stable_sort( m_shots.begin(), m_shots.end(), []( const Shot &a, const Shot &b ) { return a.start < b.start; } );
	m_programs.resize( m_shots.size(), NULL );
	for ( size_t i = 0; i < m_shots.size(); ++i )
		m_duration = std::max( m_duration, m_shots[i].start + m_shots[i].duration );

	const std::vector<DmxElement *> &groups = pMovie->Elems( "trackGroups" );
	for ( size_t g = 0; g < groups.size(); ++g )
		AddSounds( groups[g], NULL, 0, m_duration );
	for ( size_t i = 0; i < m_shots.size(); ++i )
	{
		const std::vector<DmxElement *> &shotGroups = m_shots[i].clip->Elems( "trackGroups" );
		for ( size_t g = 0; g < shotGroups.size(); ++g )
			AddSounds( shotGroups[g], m_shots[i].clip, m_shots[i].start, m_shots[i].start + m_shots[i].duration );
	}
	std::stable_sort( m_sounds.begin(), m_sounds.end(), []( const SoundCue &a, const SoundCue &b ) { return a.start < b.start; } );
	return true;
}

void Session::AddSounds( DmxElement *pGroup, const DmxElement *pShot, int nStart, int nEnd )
{
	if ( !pGroup || pGroup->Bool( "mute" ) )
		return;
	const std::vector<DmxElement *> &tracks = pGroup->Elems( "tracks" );
	for ( size_t t = 0; t < tracks.size(); ++t )
	{
		if ( !tracks[t] || tracks[t]->Bool( "mute" ) )
			continue;
		const std::vector<DmxElement *> &clips = tracks[t]->Elems( "children" );
		for ( size_t c = 0; c < clips.size(); ++c )
		{
			const DmxElement *pSound = IsType( clips[c], "DmeSoundClip" ) && !clips[c]->Bool( "mute" ) ? clips[c]->Elem( "sound" ) : NULL;
			if ( !pSound || pSound->Str( "soundname" ).empty() )
				continue;

			TimeFrame tf( clips[c] );
			SoundCue cue;
			cue.start = tf.start;
			if ( pShot )
			{
				// shot time -> session time
				TimeFrame shot( pShot );
				float flScale = shot.scale != 0.0f ? shot.scale : 1.0f;
				cue.start = shot.start + (int)( ( tf.start - shot.offset ) / flScale );
			}
			cue.end = cue.start + tf.duration;
			cue.offset = tf.offset;
			if ( cue.start < nStart )
			{
				cue.offset += nStart - cue.start;
				cue.start = nStart;
			}
			cue.end = std::min( cue.end, nEnd );
			if ( cue.end <= cue.start )
				continue;
			cue.sample = pSound->Str( "soundname" );
			cue.volume = pSound->Float( "volume", 1.0f ) * tracks[t]->Float( "volume", 1.0f ) * pGroup->Float( "volume", 1.0f );
			cue.pitch = pSound->Int( "pitch", 100 );
			m_sounds.push_back( cue );
		}
	}
}

int Session::ShotAt( int nTime ) const
{
	// Later shots win where two overlap
	for ( int i = (int)m_shots.size() - 1; i >= 0; --i )
	{
		if ( nTime >= m_shots[i].start && nTime < m_shots[i].start + m_shots[i].duration )
			return i;
	}
	// The very last moment of the movie still belongs to the last shot
	if ( !m_shots.empty() && nTime == m_shots.back().start + m_shots.back().duration )
		return (int)m_shots.size() - 1;
	return -1;
}

static AttrRef Resolve( DmxElement *e, const std::string &attr, int nIndex )
{
	AttrRef r;
	if ( e && !e->external )
	{
		r.attr = e->Find( attr.c_str() );
		r.index = r.attr && r.attr->IsArray() ? nIndex : 0;
	}
	return r;
}

void Session::BuildProgram( int nShot )
{
	ShotProgram *prog = m_programs[ nShot ] = new ShotProgram;
	DmxElement *pShot = m_shots[ nShot ].clip;
	std::vector<Operator> pending;
	std::set<const DmxElement *> seen;

	const std::vector<DmxElement *> &groups = pShot->Elems( "trackGroups" );
	for ( size_t g = 0; g < groups.size(); ++g )
	{
		if ( !groups[g] || groups[g]->Bool( "mute" ) )
			continue;
		const std::vector<DmxElement *> &tracks = groups[g]->Elems( "tracks" );
		for ( size_t t = 0; t < tracks.size(); ++t )
		{
			if ( !tracks[t] || tracks[t]->Bool( "mute" ) )
				continue;
			const std::vector<DmxElement *> &clips = tracks[t]->Elems( "children" );
			for ( size_t c = 0; c < clips.size(); ++c )
			{
				if ( !IsType( clips[c], "DmeChannelsClip" ) || clips[c]->Bool( "mute" ) )
					continue;
				const std::vector<DmxElement *> &channels = clips[c]->Elems( "channels" );
				for ( size_t k = 0; k < channels.size(); ++k )
				{
					DmxElement *ch = channels[k];
					if ( !ch || !seen.insert( ch ).second )
						continue;
					AttrRef to = Resolve( ch->Elem( "toElement" ), ch->Str( "toAttribute" ), ch->Int( "toIndex" ) );
					if ( !to.attr )
						continue;

					int nMode = ch->Int( "mode", CHANNEL_PLAY );
					if ( nMode == CHANNEL_PASS )
					{
						Operator op;
						op.from = Resolve( ch->Elem( "fromElement" ), ch->Str( "fromAttribute" ), ch->Int( "fromIndex" ) );
						if ( op.from.attr )
						{
							op.to.push_back( to );
							op.inputs.push_back( op.from.attr );
							pending.push_back( op );
						}
						continue;
					}
					if ( nMode != CHANNEL_PLAY )
						continue;

					const DmxElement *log = ch->Elem( "log" );
					const std::vector<DmxElement *> *layers = log ? &log->Elems( "layers" ) : NULL;
					const DmxElement *layer = layers && !layers->empty() ? layers->back() : NULL;
					Playback p;
					p.clip = TimeFrame( clips[c] );
					p.times = layer ? layer->Find( "times" ) : NULL;
					p.values = layer ? layer->Find( "values" ) : NULL;
					if ( !p.times || !p.values || p.times->type != DMX_TIME + DMX_ARRAY_OFFSET || !p.values->IsArray() )
						continue;
					const DmxElement *curve = log->Elem( "curveinfo" );
					if ( curve )
					{
						p.curves = layer->Find( "curvetypes" );
						if ( p.curves && p.curves->type != DMX_INT + DMX_ARRAY_OFFSET )
							p.curves = NULL;
						if ( layer->Find( "tangents" ) || curve->Find( "tangents" ) )
							NoteUnsupported( "graph editor tangents (played as plain curves)" );
					}
					if ( log->Bool( "usedefaultvalue" ) )
						p.fallback = log->Find( "defaultvalue" );
					p.to = to.attr;
					p.toIndex = to.index;
					prog->playbacks.push_back( p );
				}
			}
		}
	}

	std::vector<DmxElement *> ops = pShot->Elems( "operators" );
	const std::vector<DmxElement *> &sets = pShot->Elems( "animationSets" );
	for ( size_t s = 0; s < sets.size(); ++s )
	{
		if ( sets[s] )
		{
			const std::vector<DmxElement *> &o = sets[s]->Elems( "operators" );
			ops.insert( ops.end(), o.begin(), o.end() );
		}
	}
	for ( size_t i = 0; i < ops.size(); ++i )
	{
		DmxElement *e = ops[i];
		if ( !e || !seen.insert( e ).second )
			continue;
		if ( e->type == "DmeExpressionOperator" )
		{
			Operator op;
			op.isExpr = true;
			AttrRef result = Resolve( e, "result", 0 );
			if ( !result.attr || result.attr->type != DMX_FLOAT )
				continue;
			if ( !op.expr.Compile( e->Str( "expr" ), e ) )
			{
				NoteUnsupported( "expression \"" + e->Str( "expr" ) + "\"" );
				continue;
			}
			op.to.push_back( result );
			op.inputs = op.expr.Inputs();
			pending.push_back( op );
		}
		else if ( e->type == "DmeConnectionOperator" )
		{
			Operator op;
			const DmxElement *in = e->Elem( "input" );
			if ( in )
				op.from = Resolve( in->Elem( "element" ), in->Str( "attributeName" ), in->Int( "attributeIndex" ) );
			const std::vector<DmxElement *> &outs = e->Elems( "outputs" );
			for ( size_t o = 0; o < outs.size(); ++o )
			{
				AttrRef to = outs[o] ? Resolve( outs[o]->Elem( "element" ), outs[o]->Str( "attributeName" ), outs[o]->Int( "attributeIndex" ) ) : AttrRef();
				if ( to.attr )
					op.to.push_back( to );
			}
			if ( op.from.attr && !op.to.empty() )
			{
				op.inputs.push_back( op.from.attr );
				pending.push_back( op );
			}
		}
		else if ( e->type == "DmeGlobalFlexControllerOperator" || e->type == "DmeTransformControl" || e->type == "DmeChannel" )
		{
			// Flex weights are read straight off the operator, controls are only a UI handle,
			// and channels were collected from their clips above.
		}
		else
		{
			NoteUnsupported( e->type );
		}
	}

	// Order operators so that each one runs after whatever writes its inputs
	std::map<const DmxAttr *, std::vector<int> > writers;
	for ( size_t i = 0; i < pending.size(); ++i )
	{
		for ( size_t k = 0; k < pending[i].to.size(); ++k )
			writers[ pending[i].to[k].attr ].push_back( (int)i );
	}
	std::vector<int> state( pending.size(), 0 );	// 0 new, 1 waiting for inputs, 2 done
	for ( size_t i = 0; i < pending.size(); ++i )
	{
		std::vector<int> stack( 1, (int)i );
		while ( !stack.empty() )
		{
			int n = stack.back();
			if ( state[n] == 2 )
			{
				stack.pop_back();
				continue;
			}
			bool bReady = true;
			if ( state[n] == 0 )
			{
				state[n] = 1;
				for ( size_t k = 0; k < pending[n].inputs.size(); ++k )
				{
					std::map<const DmxAttr *, std::vector<int> >::iterator it = writers.find( pending[n].inputs[k] );
					if ( it == writers.end() )
						continue;
					for ( size_t w = 0; w < it->second.size(); ++w )
					{
						if ( state[ it->second[w] ] == 0 )	// 1 here would be a loop; just use last frame's value
						{
							stack.push_back( it->second[w] );
							bReady = false;
						}
					}
				}
			}
			if ( bReady )
			{
				state[n] = 2;
				stack.pop_back();
				prog->operators.push_back( pending[n] );
			}
		}
	}
}

void Session::RunOperator( const Operator &op )
{
	if ( op.isExpr )
	{
		op.to[0].attr->floats[0] = op.expr.Run();
		return;
	}
	for ( size_t i = 0; i < op.to.size(); ++i )
		CopyValue( op.from.attr, op.from.index, op.to[i].attr, op.to[i].index );
}

void Session::Evaluate( int nTime )
{
	m_models.clear();
	m_lights.clear();
	m_camera.valid = false;
	m_active = ShotAt( nTime );
	if ( m_active < 0 )
		return;

	if ( !m_programs[ m_active ] )
		BuildProgram( m_active );
	const ShotProgram &prog = *m_programs[ m_active ];
	const DmxElement *pShot = m_shots[ m_active ].clip;

	int nShotTime = TimeFrame( pShot ).ToChild( nTime );
	for ( size_t i = 0; i < prog.playbacks.size(); ++i )
		prog.playbacks[i].Run( nShotTime );
	for ( size_t i = 0; i < prog.operators.size(); ++i )
		RunOperator( prog.operators[i] );

	m_camera.element = pShot->Elem( "camera" );
	const DmxElement *pScene = pShot->Elem( "scene" );
	if ( pScene )
		GatherScene( pScene, Transform(), true, 0 );

	// The shot camera doesn't have to be part of the scene tree
	if ( m_camera.element && !m_camera.valid )
	{
		m_camera.valid = true;
		m_camera.world = ReadTransform( m_camera.element->Elem( "transform" ) );
	}
	if ( m_camera.valid )
	{
		m_camera.fov = m_camera.element->Float( "fieldOfView", 75.0f );
		m_camera.zNear = m_camera.element->Float( "zNear", 3.0f );
		m_camera.zFar = m_camera.element->Float( "zFar", 28400.0f );
	}
}

void Session::GatherScene( const DmxElement *pDag, const Transform &parent, bool bParentVisible, int nDepth )
{
	if ( nDepth > 256 )
		return;
	DmxElement *e = const_cast<DmxElement *>( pDag );
	Transform world = Concat( parent, ReadTransform( e->Elem( "transform" ) ) );
	bool bVisible = bParentVisible && e->Bool( "visible", true );

	if ( e == m_camera.element )
	{
		m_camera.valid = true;
		m_camera.world = world;
	}

	if ( e->type == "DmeGameModel" )
	{
		GatherModel( e, world, bVisible );
		return;		// its children are the bones
	}
	if ( e->type == "DmeProjectedLight" )
	{
		LightState l;
		l.element = e;
		l.visible = bVisible;
		l.world = world;
		const DmxAttr *c = e->Find( "color" );
		for ( int i = 0; i < 3; ++i )
			l.color[i] = c && c->type == DMX_COLOR ? c->ints[i] / 255.0f : 1.0f;
		l.intensity = e->Float( "intensity", 1.0f );
		l.horizontalFov = e->Float( "horizontalFOV", 45.0f );
		l.verticalFov = e->Float( "verticalFOV", 45.0f );
		l.minDistance = e->Float( "minDistance", 10.0f );
		l.maxDistance = e->Float( "maxDistance", 1000.0f );
		l.constantAtten = e->Float( "constantAttenuation", 0.0f );
		l.linearAtten = e->Float( "linearAttenuation", 0.0f );
		l.quadraticAtten = e->Float( "quadraticAttenuation", 1500.0f );
		l.castsShadows = e->Bool( "castsShadows", true );
		l.shadowDepthBias = e->Float( "shadowDepthBias", 0.0005f );
		l.shadowSlopeBias = e->Float( "shadowSlopeScaleDepthBias", 2.0f );
		l.shadowFilterSize = e->Float( "shadowFilterSize", 3.0f );
		l.shadowAtten = e->Float( "shadowAtten", 0.0f );
		l.texture = e->Str( "texture" );
		m_lights.push_back( l );
	}
	else if ( e->type != "DmeDag" && e->type != "DmeCamera" && e->type != "DmeJoint" && e->type != "DmeRigHandle" )
	{
		// Reported once per object instead of once per frame
		if ( bVisible && !m_unsupported.count( e->type ) )
			NoteUnsupported( e->type );
	}

	const std::vector<DmxElement *> &children = e->Elems( "children" );
	for ( size_t i = 0; i < children.size(); ++i )
	{
		if ( children[i] )
			GatherScene( children[i], world, bVisible, nDepth + 1 );
	}
}

// "bone 12 (bip_head)" -> bip_head
static std::string BoneName( const std::string &s )
{
	size_t a = s.find( '(' ), b = s.rfind( ')' );
	if ( s.compare( 0, 5, "bone " ) == 0 && a != std::string::npos && b != std::string::npos && b > a )
		return s.substr( a + 1, b - a - 1 );
	return s;
}

void Session::GatherModel( DmxElement *e, const Transform &world, bool bVisible )
{
	m_models.push_back( ModelState() );
	ModelState &m = m_models.back();
	m.element = e;
	m.modelName = e->Str( "modelName" );
	m.visible = bVisible;
	m.skin = e->Int( "skin" );
	m.body = e->Int( "body" );
	m.sequence = e->Int( "sequence" );
	m.world = world;
	m.proceduralBones = e->Bool( "evaluateProceduralBones" );
	float view[3];
	m.hasViewTarget = e->Vec( "viewTarget", view, 3 ) && ( view[0] != 0.0f || view[1] != 0.0f || view[2] != 0.0f );
	if ( m.hasViewTarget )
		m.viewTarget = Vec3( view[0], view[1], view[2] );

	const std::vector<DmxElement *> &bones = e->Elems( "bones" );
	m.bones.resize( bones.size() );
	for ( size_t i = 0; i < bones.size(); ++i )
	{
		if ( !bones[i] )
			continue;
		// Bones are transforms in older sessions and dags holding a transform in newer ones
		const DmxElement *t = bones[i]->type == "DmeTransform" ? bones[i] : bones[i]->Elem( "transform" );
		m.bones[i].name = BoneName( bones[i]->name );
		m.bones[i].local = ReadTransform( t );
	}

	const std::vector<DmxElement *> &flexes = e->Elems( "globalFlexControllers" );
	m.flexes.reserve( flexes.size() );
	for ( size_t i = 0; i < flexes.size(); ++i )
	{
		if ( flexes[i] )
			m.flexes.push_back( std::make_pair( flexes[i]->name, flexes[i]->Float( "flexWeight" ) ) );
	}
}

//-----------------------------------------------------------------------------
// Authoring
//-----------------------------------------------------------------------------
static DmxElement *CreateTransform( DmxDocument &doc, const std::string &name, const Transform &t )
{
	DmxElement *e = doc.Create( "DmeTransform", name );
	const float p[3] = { t.pos.x, t.pos.y, t.pos.z };
	const float r[4] = { t.rot.x, t.rot.y, t.rot.z, t.rot.w };
	e->SetVec( "position", DMX_VECTOR3, p );
	e->SetVec( "orientation", DMX_QUATERNION, r );
	return e;
}

static DmxElement *CreateDag( DmxDocument &doc, const char *pszType, const std::string &name, const Transform &t )
{
	DmxElement *e = doc.Create( pszType, name );
	e->SetElem( "transform", CreateTransform( doc, name, t ) );
	e->SetElem( "shape", NULL );
	e->SetBool( "visible", true );
	e->Array( "children", DMX_ELEMENT );
	return e;
}

static DmxElement *CreateTrackGroup( DmxDocument &doc, const char *pszName )
{
	DmxElement *g = doc.Create( "DmeTrackGroup", pszName );
	g->Array( "tracks", DMX_ELEMENT );
	g->SetBool( "visible", true );
	g->SetBool( "mute", false );
	return g;
}

static DmxElement *CreateTrack( DmxDocument &doc, const char *pszName, int nClipType )
{
	DmxElement *t = doc.Create( "DmeTrack", pszName );
	t->Array( "children", DMX_ELEMENT );
	t->SetBool( "collapsed", true );
	t->SetBool( "mute", false );
	t->SetBool( "synched", true );
	t->SetInt( "clipType", nClipType );
	t->SetFloat( "volume", 1.0f );
	return t;
}

enum { CLIP_CHANNELS = 0, CLIP_SOUND = 1, CLIP_FX = 2, CLIP_FILM = 3 };	// DmeClipType_t

static DmxElement *CreateFilmClip( DmxDocument &doc, const std::string &name, const std::string &map, int nStart, int nDuration )
{
	DmxElement *c = doc.Create( "DmeFilmClip", name );
	c->SetElem( "timeFrame", CreateTimeFrame( doc, nStart, nDuration ) );
	c->SetBool( "mute", false );
	c->Array( "trackGroups", DMX_ELEMENT );
	c->SetElem( "materialOverlay", NULL );
	c->SetStr( "mapname", map );
	c->SetElem( "camera", NULL );
	c->Array( "monitorCameras", DMX_ELEMENT );
	c->SetElem( "scene", NULL );
	c->Array( "operators", DMX_ELEMENT );
	c->SetElem( "subClipTrackGroup", NULL );
	c->Array( "animationSets", DMX_ELEMENT );
	return c;
}

void Session::CreateNew( const std::string &name, const std::string &mapName, int nDuration )
{
	// Replaces the document's contents by loading an empty one, which also resets the header
	static const char s_Empty[] =
		"<!-- dmx encoding keyvalues2 1 format sfm_session 20 -->\n"
		"\"DmElement\" { \"name\" \"string\" \"session\" \"activeClip\" \"element\" \"\" "
		"\"miscBin\" \"element_array\" [ ] \"cameraBin\" \"element_array\" [ ] \"clipBin\" \"element_array\" [ ] }";
	doc.Load( s_Empty, sizeof( s_Empty ) - 1 );

	DmxElement *movie = CreateFilmClip( doc, name, mapName, 0, 0 );
	DmxElement *film = CreateTrackGroup( doc, "subClipTrackGroup" );
	film->Append( "tracks", CreateTrack( doc, "Film", CLIP_FILM ) );
	movie->SetElem( "subClipTrackGroup", film );
	DmxElement *sound = CreateTrackGroup( doc, "Sound" );
	sound->Append( "tracks", CreateTrack( doc, "Dialog", CLIP_SOUND ) );
	sound->Append( "tracks", CreateTrack( doc, "Music", CLIP_SOUND ) );
	sound->Append( "tracks", CreateTrack( doc, "Effects", CLIP_SOUND ) );
	movie->Append( "trackGroups", sound );
	doc.root->SetElem( "activeClip", movie );
	doc.root->Append( "clipBin", movie );
	Attach();
	AddShot( "shot1", mapName, nDuration );
}

int Session::AddShot( const std::string &name, const std::string &mapName, int nDuration )
{
	DmxElement *movie = doc.root ? doc.root->Elem( "activeClip" ) : NULL;
	DmxElement *film = movie ? movie->Elem( "subClipTrackGroup" ) : NULL;
	if ( !film || film->Elems( "tracks" ).empty() || nDuration <= 0 )
		return -1;

	int nStart = 0;
	for ( size_t i = 0; i < m_shots.size(); ++i )
		nStart = std::max( nStart, m_shots[i].start + m_shots[i].duration );

	DmxElement *shot = CreateFilmClip( doc, name, mapName, nStart, nDuration );
	DmxElement *scene = CreateDag( doc, "DmeDag", "scene", Transform() );
	DmxElement *cameras = CreateDag( doc, "DmeDag", "Cameras", Transform() );
	DmxElement *camera = CreateDag( doc, "DmeCamera", "camera1", Transform() );
	camera->SetFloat( "fieldOfView", 75.0f );
	camera->SetFloat( "zNear", 3.0f );
	camera->SetFloat( "zFar", 28400.0f );
	camera->SetFloat( "focalDistance", 72.0f );
	camera->SetFloat( "aperture", 0.2f );
	camera->SetFloat( "shutterSpeed", 1.0f / 48.0f );
	camera->SetFloat( "toneMapScale", 1.0f );
	camera->SetFloat( "bloomScale", 0.0f );
	cameras->Append( "children", camera );
	scene->Append( "children", cameras );
	shot->SetElem( "scene", scene );
	shot->SetElem( "camera", camera );

	DmxElement *group = CreateTrackGroup( doc, "channelTrackGroup" );
	group->Append( "tracks", CreateTrack( doc, "animSetEditorChannels", CLIP_CHANNELS ) );
	shot->Append( "trackGroups", group );

	film->Elems( "tracks" )[0]->Append( "children", shot );
	movie->Elem( "timeFrame" )->SetTime( "duration", nStart + nDuration );
	Attach();
	return (int)m_shots.size() - 1;
}

static DmxElement *SceneGroup( DmxDocument &doc, DmxElement *pShot, const char *pszName )
{
	DmxElement *scene = pShot->Elem( "scene" );
	if ( !scene )
	{
		scene = CreateDag( doc, "DmeDag", "scene", Transform() );
		pShot->SetElem( "scene", scene );
	}
	const std::vector<DmxElement *> &children = scene->Elems( "children" );
	for ( size_t i = 0; i < children.size(); ++i )
	{
		if ( children[i] && children[i]->name == pszName )
			return children[i];
	}
	DmxElement *g = CreateDag( doc, "DmeDag", pszName, Transform() );
	scene->Append( "children", g );
	return g;
}

DmxElement *Session::AddModel( int nShot, const std::string &modelName, const std::vector<BoneState> &bones )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() )
		return NULL;
	std::string name = modelName;
	size_t slash = name.find_last_of( "/\\" );
	if ( slash != std::string::npos )
		name = name.substr( slash + 1 );
	if ( name.size() > 4 && name.compare( name.size() - 4, 4, ".mdl" ) == 0 )
		name.resize( name.size() - 4 );

	DmxElement *m = CreateDag( doc, "DmeGameModel", name, Transform() );
	m->SetStr( "modelName", modelName );
	m->SetInt( "skin", 0 );
	m->SetInt( "body", 0 );
	m->SetInt( "sequence", 0 );
	m->SetInt( "flags", 0 );
	m->Array( "flexWeights", DMX_FLOAT );
	m->Array( "globalFlexControllers", DMX_ELEMENT );
	m->Array( "bones", DMX_ELEMENT );
	for ( size_t i = 0; i < bones.size(); ++i )
	{
		char sz[300];
		snprintf( sz, sizeof( sz ), "bone %d (%s)", (int)i, bones[i].name.c_str() );
		m->Append( "bones", CreateTransform( doc, sz, bones[i].local ) );
	}
	SceneGroup( doc, m_shots[ nShot ].clip, "Models" )->Append( "children", m );
	Attach();
	return m;
}

DmxElement *Session::AddLight( int nShot, const std::string &name )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() )
		return NULL;
	DmxElement *l = CreateDag( doc, "DmeProjectedLight", name, Transform() );
	l->SetColor( "color", 255, 255, 255, 255 );
	l->SetFloat( "intensity", 1000.0f );
	l->SetFloat( "constantAttenuation", 0.0f );
	l->SetFloat( "linearAttenuation", 0.0f );
	l->SetFloat( "quadraticAttenuation", 1500.0f );
	l->SetFloat( "minDistance", 10.0f );
	l->SetFloat( "maxDistance", 1000.0f );
	l->SetFloat( "horizontalFOV", 45.0f );
	l->SetFloat( "verticalFOV", 45.0f );
	l->SetBool( "castsShadows", true );
	l->SetFloat( "shadowDepthBias", 0.0005f );
	l->SetFloat( "shadowSlopeScaleDepthBias", 2.0f );
	l->SetFloat( "shadowFilterSize", 3.0f );
	l->SetFloat( "shadowAtten", 0.0f );
	l->SetStr( "texture", "effects/flashlight001" );
	SceneGroup( doc, m_shots[ nShot ].clip, "Lights" )->Append( "children", l );
	Attach();
	return l;
}

static const struct { int type; const char *log; const char *layer; } s_LogTypes[] =
{
	{ DMX_FLOAT,		"DmeFloatLog",		"DmeFloatLogLayer" },
	{ DMX_VECTOR3,		"DmeVector3Log",	"DmeVector3LogLayer" },
	{ DMX_QUATERNION,	"DmeQuaternionLog",	"DmeQuaternionLogLayer" },
};

DmxElement *Session::FindOrCreateChannel( int nShot, DmxElement *pTarget, const char *pszAttr, int nBaseType )
{
	DmxElement *pShot = m_shots[ nShot ].clip;
	DmxElement *pTrack = NULL;
	const std::vector<DmxElement *> &groups = pShot->Elems( "trackGroups" );
	for ( size_t g = 0; g < groups.size(); ++g )
	{
		const std::vector<DmxElement *> empty;
		const std::vector<DmxElement *> &tracks = groups[g] ? groups[g]->Elems( "tracks" ) : empty;
		for ( size_t t = 0; t < tracks.size(); ++t )
		{
			if ( !tracks[t] )
				continue;
			if ( tracks[t]->name == "animSetEditorChannels" )
				pTrack = tracks[t];
			const std::vector<DmxElement *> &clips = tracks[t]->Elems( "children" );
			for ( size_t c = 0; c < clips.size(); ++c )
			{
				if ( !IsType( clips[c], "DmeChannelsClip" ) )
					continue;
				const std::vector<DmxElement *> &channels = clips[c]->Elems( "channels" );
				for ( size_t k = 0; k < channels.size(); ++k )
				{
					if ( channels[k] && channels[k]->Elem( "toElement" ) == pTarget && channels[k]->Str( "toAttribute" ) == pszAttr )
						return channels[k];
				}
			}
		}
	}

	if ( !pTrack )
	{
		DmxElement *group = CreateTrackGroup( doc, "channelTrackGroup" );
		pTrack = CreateTrack( doc, "animSetEditorChannels", CLIP_CHANNELS );
		group->Append( "tracks", pTrack );
		pShot->Append( "trackGroups", group );
	}

	const char *pszLog = NULL, *pszLayer = NULL;
	for ( size_t i = 0; i < sizeof( s_LogTypes ) / sizeof( s_LogTypes[0] ); ++i )
	{
		if ( s_LogTypes[i].type == nBaseType )
		{
			pszLog = s_LogTypes[i].log;
			pszLayer = s_LogTypes[i].layer;
		}
	}
	if ( !pszLog )
		return NULL;

	// One channels clip per animated object, spanning the whole shot
	TimeFrame shot( pShot );
	DmxElement *clip = NULL;
	const std::vector<DmxElement *> &clips = pTrack->Elems( "children" );
	for ( size_t c = 0; c < clips.size(); ++c )
	{
		if ( IsType( clips[c], "DmeChannelsClip" ) && clips[c]->name == pTarget->name )
			clip = clips[c];
	}
	if ( !clip )
	{
		clip = doc.Create( "DmeChannelsClip", pTarget->name );
		clip->SetElem( "timeFrame", CreateTimeFrame( doc, 0, shot.duration ) );
		clip->SetBool( "mute", false );
		clip->Array( "channels", DMX_ELEMENT );
		pTrack->Append( "children", clip );
	}

	std::string name = pTarget->name + "_" + pszAttr;
	DmxElement *layer = doc.Create( pszLayer, name );
	layer->Array( "times", DMX_TIME );
	layer->Array( "curvetypes", DMX_INT );
	layer->Array( "values", nBaseType );
	DmxElement *log = doc.Create( pszLog, name );
	log->Append( "layers", layer );
	log->SetElem( "curveinfo", NULL );
	log->SetBool( "usedefaultvalue", false );
	log->Get( "defaultvalue", nBaseType );

	DmxElement *ch = doc.Create( "DmeChannel", name );
	ch->SetElem( "fromElement", NULL );
	ch->SetStr( "fromAttribute", "" );
	ch->SetInt( "fromIndex", 0 );
	ch->SetElem( "toElement", pTarget );
	ch->SetStr( "toAttribute", pszAttr );
	ch->SetInt( "toIndex", 0 );
	ch->SetInt( "mode", CHANNEL_PLAY );
	ch->SetElem( "log", log );
	clip->Append( "channels", ch );

	Attach();
	return ch;
}

bool Session::SetKey( int nShot, DmxElement *pTarget, const char *pszAttr, int nBaseType, int nTime, const float *pValue )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() || !pTarget )
		return false;
	const Shot &shot = m_shots[ nShot ];
	if ( nTime < shot.start || nTime > shot.start + shot.duration )
		return false;
	const DmxElement *pShot = shot.clip;
	const DmxAttr *pAttr = pTarget->Find( pszAttr );
	if ( !pAttr || pAttr->type != nBaseType )
		return false;

	DmxElement *ch = FindOrCreateChannel( nShot, pTarget, pszAttr, nBaseType );
	DmxElement *log = ch ? ch->Elem( "log" ) : NULL;
	if ( !log || log->Elems( "layers" ).empty() || !log->Elems( "layers" ).back() )
		return false;
	DmxElement *layer = log->Elems( "layers" ).back();
	DmxAttr *times = layer->Find( "times" ), *values = layer->Find( "values" );
	if ( !times || !values || times->type != DMX_TIME + DMX_ARRAY_OFFSET || values->type != nBaseType + DMX_ARRAY_OFFSET
		|| times->Count() != values->Count() )
		return false;

	// The channel may sit in a clip with its own time mapping
	const DmxElement *pClip = NULL;
	const std::vector<DmxElement *> &groups = pShot->Elems( "trackGroups" );
	for ( size_t g = 0; g < groups.size() && !pClip; ++g )
	{
		if ( !groups[g] )
			continue;
		const std::vector<DmxElement *> &tracks = groups[g]->Elems( "tracks" );
		for ( size_t t = 0; t < tracks.size() && !pClip; ++t )
		{
			if ( !tracks[t] )
				continue;
			const std::vector<DmxElement *> &clips = tracks[t]->Elems( "children" );
			for ( size_t c = 0; c < clips.size() && !pClip; ++c )
			{
				if ( !clips[c] )
					continue;
				const std::vector<DmxElement *> &channels = clips[c]->Elems( "channels" );
				if ( std::find( channels.begin(), channels.end(), ch ) != channels.end() )
					pClip = clips[c];
			}
		}
	}
	int t = TimeFrame( pClip ).ToChild( TimeFrame( pShot ).ToChild( nTime ) );
	if ( !pClip )
		return false;

	int nComp = DmxAttr::Components( nBaseType );
	int i = (int)( std::lower_bound( times->ints.begin(), times->ints.end(), t ) - times->ints.begin() );
	DmxAttr *curves = layer->Find( "curvetypes" );
	bool bCurves = curves && curves->type == DMX_INT + DMX_ARRAY_OFFSET && (int)curves->ints.size() == times->Count() && !curves->ints.empty();
	if ( i == times->Count() || times->ints[i] != t )
	{
		times->ints.insert( times->ints.begin() + i, t );
		values->floats.insert( values->floats.begin() + i * nComp, nComp, 0.0f );
		if ( bCurves )
			curves->ints.insert( curves->ints.begin() + i, CURVE_DEFAULT );
	}
	std::copy( pValue, pValue + nComp, values->floats.begin() + i * nComp );
	return true;
}

bool Session::KeyTransform( int nShot, DmxElement *pTransform, int nTime, const Transform &t )
{
	const float p[3] = { t.pos.x, t.pos.y, t.pos.z };
	const float r[4] = { t.rot.x, t.rot.y, t.rot.z, t.rot.w };
	return SetKey( nShot, pTransform, "position", DMX_VECTOR3, nTime, p )
		&& SetKey( nShot, pTransform, "orientation", DMX_QUATERNION, nTime, r );
}

bool Session::KeyFloat( int nShot, DmxElement *pTarget, const char *pszAttr, int nTime, float fl )
{
	return SetKey( nShot, pTarget, pszAttr, DMX_FLOAT, nTime, &fl );
}

bool Session::KeyCamera( int nShot, int nTime, const Transform &t, float flFov )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() )
		return false;
	DmxElement *cam = m_shots[ nShot ].clip->Elem( "camera" );
	return cam && KeyTransform( nShot, cam->Elem( "transform" ), nTime, t ) && KeyFloat( nShot, cam, "fieldOfView", nTime, flFov );
}

} // namespace sfm
