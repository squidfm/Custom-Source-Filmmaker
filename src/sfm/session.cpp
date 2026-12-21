//========= Custom Source Filmmaker ============//
//
// Purpose: Session playback and authoring. See session.h
//
//==============================================//
#include "session.h"
#include "session_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <algorithm>
#include <memory>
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

Quat Normalized( const Quat &q )
{
	float l = sqrtf( q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w );
	if ( !( l > 1e-12f ) )
		return Quat();
	return Quat( q.x / l, q.y / l, q.z / l, q.w / l );
}

Vec3 QuatToEuler( const Quat &q )
{
	const float deg = 57.2957795131f;
	float s = 2.0f * ( q.w * q.y - q.x * q.z );
	return Vec3(
		atan2f( 2.0f * ( q.y * q.z + q.w * q.x ), 1.0f - 2.0f * ( q.x * q.x + q.y * q.y ) ) * deg,
		asinf( s < -1.0f ? -1.0f : ( s > 1.0f ? 1.0f : s ) ) * deg,
		atan2f( 2.0f * ( q.x * q.y + q.w * q.z ), 1.0f - 2.0f * ( q.y * q.y + q.z * q.z ) ) * deg );
}

Quat EulerToQuat( const Vec3 &e )
{
	const float half = 0.01745329252f * 0.5f;
	float sr = sinf( e.x * half ), cr = cosf( e.x * half );
	float sp = sinf( e.y * half ), cp = cosf( e.y * half );
	float sy = sinf( e.z * half ), cy = cosf( e.z * half );
	return Quat( sr * cp * cy - cr * sp * sy, cr * sp * cy + sr * cp * sy, cr * cp * sy - sr * sp * cy, cr * cp * cy + sr * sp * sy );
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

Transform Inverse( const Transform &t )
{
	Transform r;
	r.rot = Quat( -t.rot.x, -t.rot.y, -t.rot.z, t.rot.w );
	Vec3 v = QuatRotate( r.rot, t.pos );
	r.pos = Vec3( -v.x, -v.y, -v.z );
	return r;
}

Transform ReadTransform( const DmxElement *e )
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
// Compiled animation of one shot
//-----------------------------------------------------------------------------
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

void SampleFloats( const DmxAttr *times, const DmxAttr *values, const DmxAttr *curves, int t, float *pOut )
{
	int nBase = values->BaseType(), nComp = DmxAttr::Components( nBase );
	int nKeys = std::min( (int)times->ints.size(), values->Count() );
	const int32_t *pTimes = &times->ints[0];
	int hi = (int)( std::upper_bound( pTimes, pTimes + nKeys, t ) - pTimes );
	int lo = std::max( hi - 1, 0 );
	if ( hi == 0 || hi >= nKeys || pTimes[lo] == t )
	{
		std::copy( &values->floats[ lo * nComp ], &values->floats[ lo * nComp ] + nComp, pOut );
		return;
	}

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
	bool bSpline = nCurve == CURVE_DEFAULT || nCurve == CURVE_CATMULL_NX;

	const float *a = &values->floats[ lo * nComp ];
	const float *b = &values->floats[ hi * nComp ];
	if ( nBase == DMX_QUATERNION && !bSpline )
	{
		Quat q = QuatSlerp( Quat( a[0], a[1], a[2], a[3] ), Quat( b[0], b[1], b[2], b[3] ), f );
		pOut[0] = q.x; pOut[1] = q.y; pOut[2] = q.z; pOut[3] = q.w;
		return;
	}
	if ( bSpline )
	{
		// Catmull-Rom through the neighbouring keys, with tangents scaled for uneven spacing
		int p = lo > 0 ? lo - 1 : lo, n = hi + 1 < nKeys ? hi + 1 : hi;
		const float *pp = &values->floats[ p * nComp ];
		const float *pn = &values->floats[ n * nComp ];
		float sp = 1.0f, sb = 1.0f, sn = 1.0f;
		if ( nBase == DMX_QUATERNION )
		{
			// q and -q are the same rotation; pick signs so that the four keys lie close together
			float db = 0, dp = 0, dn = 0;
			for ( int i = 0; i < 4; ++i )
			{
				db += a[i] * b[i];
				dp += a[i] * pp[i];
				dn += b[i] * pn[i];
			}
			sb = db < 0 ? -1.0f : 1.0f;
			sp = dp < 0 ? -1.0f : 1.0f;
			sn = dn < 0 ? -sb : sb;
		}
		float dt = (float)( pTimes[hi] - pTimes[lo] );
		float f2 = f * f, f3 = f2 * f;
		for ( int i = 0; i < nComp; ++i )
		{
			float m0 = ( sb * b[i] - sp * pp[i] ) * dt / (float)( pTimes[hi] - pTimes[p] );
			float m1 = ( sn * pn[i] - a[i] ) * dt / (float)( pTimes[n] - pTimes[lo] );
			pOut[i] = ( 2 * f3 - 3 * f2 + 1 ) * a[i] + ( f3 - 2 * f2 + f ) * m0 + ( 3 * f2 - 2 * f3 ) * sb * b[i] + ( f3 - f2 ) * m1;
		}
		if ( nBase == DMX_QUATERNION )
		{
			Quat q = Normalized( Quat( pOut[0], pOut[1], pOut[2], pOut[3] ) );
			pOut[0] = q.x; pOut[1] = q.y; pOut[2] = q.z; pOut[3] = q.w;
		}
		return;
	}
	for ( int i = 0; i < nComp; ++i )
		pOut[i] = a[i] + ( b[i] - a[i] ) * f;
}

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
	int nBase = values->BaseType();
	if ( DmxAttr::UsesFloats( nBase ) )
	{
		int nComp = DmxAttr::Components( nBase );
		if ( to->BaseType() == nBase && toIndex >= 0 && toIndex < to->Count() )
			SampleFloats( times, values, curves, t, &to->floats[ toIndex * nComp ] );
		return;
	}

	const int32_t *pTimes = &times->ints[0];
	int hi = (int)( std::upper_bound( pTimes, pTimes + nKeys, t ) - pTimes );
	int lo = std::max( hi - 1, 0 );
	if ( nBase != DMX_COLOR || hi == 0 || hi >= nKeys )
	{
		CopyValue( values, lo, to, toIndex );	// these types step from key to key
		return;
	}
	if ( to->BaseType() != nBase || toIndex < 0 || toIndex >= to->Count() )
		return;
	float f = (float)( (double)( t - pTimes[lo] ) / ( (double)pTimes[hi] - pTimes[lo] ) );
	for ( int i = 0; i < 4; ++i )
	{
		float a = (float)values->ints[ lo * 4 + i ], b = (float)values->ints[ hi * 4 + i ];
		to->ints[ toIndex * 4 + i ] = (int)( a + ( b - a ) * f + 0.5f );
	}
}

//-----------------------------------------------------------------------------
// Session
//-----------------------------------------------------------------------------
Session::Session() : m_duration( 0 ), m_active( -1 ), m_undoDepth( 0 ), m_revision( 0 ), m_clipsShot( -1 ),
	m_modelInfoFn( NULL ), m_parentsShot( -1 ), m_bakeStep( TIME_UNITS_PER_SECOND / 24 )
{
	m_camera = CameraState();
	m_camera.fov = 75.0f;
}

Session::~Session()
{
	for ( size_t i = 0; i < m_programs.size(); ++i )
		delete m_programs[i];
}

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
	m_clips.clear();
	m_clipsShot = -1;
	m_parents.clear();
	m_parentsShot = -1;
	++m_revision;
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

AttrRef Resolve( DmxElement *e, const std::string &attr, int nIndex )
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
		else if ( e->type == "DmePackColorOperator" || e->type == "DmePackVector3Operator" || e->type == "DmePackVector2Operator" )
		{
			// Several numbers into one color or vector
			bool bColor = e->type == "DmePackColorOperator";
			static const char *names[2][4] = { { "x", "y", "z", "w" }, { "red", "green", "blue", "alpha" } };
			Operator op;
			op.pack = true;
			AttrRef to = Resolve( e, bColor ? "color" : "vector", 0 );
			for ( int k = 0; to.attr && k < ( bColor ? 4 : e->type == "DmePackVector3Operator" ? 3 : 2 ); ++k )
			{
				const DmxAttr *in = e->Find( names[ bColor ][k] );
				if ( in && in->type == DMX_FLOAT )
					op.inputs.push_back( in );
			}
			if ( to.attr && !op.inputs.empty() && ( to.attr->type == DMX_COLOR || (int)to.attr->floats.size() >= (int)op.inputs.size() ) )
			{
				op.to.push_back( to );
				pending.push_back( op );
			}
		}
		else if ( e->type.compare( 0, 6, "DmeRig" ) == 0 )
		{
			Operator op;
			if ( ReadConstraint( e, op ) )
				pending.push_back( op );
			else if ( e->type != "DmeRig" )
				NoteUnsupported( e->type );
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
	if ( op.constraint )
	{
		RunConstraint( *op.constraint );
		return;
	}
	if ( op.pack )
	{
		DmxAttr *to = op.to[0].attr;
		for ( size_t i = 0; i < op.inputs.size(); ++i )
		{
			float f = op.inputs[i]->floats[0];
			if ( to->type == DMX_COLOR )
				to->ints[i] = (int)( std::min( std::max( f, 0.0f ), 1.0f ) * 255.0f + 0.5f );
			else
				to->floats[i] = f;
		}
		return;
	}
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
		m_camera.focalDistance = m_camera.element->Float( "focalDistance", 72.0f );
		m_camera.aperture = m_camera.element->Float( "aperture", 0.0f );
		m_camera.toneMapScale = m_camera.element->Float( "toneMapScale", 1.0f );
		m_camera.bloomScale = m_camera.element->Float( "bloomScale", 0.0f );
		m_camera.ssaoBias = m_camera.element->Float( "SSAOBias", 0.0f );
		m_camera.ssaoStrength = m_camera.element->Float( "SSAOStrength", 0.0f );
		m_camera.ssaoRadius = m_camera.element->Float( "SSAORadius", 0.0f );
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

		// Its children are the bones, but other things can hang on those
		EnsureNodes();
		std::map<const DmxElement *, std::vector< std::pair<const DmxElement *, const DmxElement *> > >::const_iterator it = m_attached.find( e );
		for ( size_t i = 0; it != m_attached.end() && i < it->second.size(); ++i )
			GatherScene( it->second[i].first, NodeWorld( it->second[i].second ), bVisible, nDepth + 1 );
		return;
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
std::string BoneName( const std::string &s )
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

	EnsureNodes();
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

		// A bone that was given another parent; the model still wants it relative to its own
		std::map<const DmxElement *, const DmxElement *>::const_iterator own = m_boneParents.find( t ), now = m_parents.find( t );
		if ( own != m_boneParents.end() && now != m_parents.end() && own->second != now->second )
			m.bones[i].local = Concat( Inverse( NodeWorld( own->second ) ), NodeWorld( t ) );
	}

	const std::vector<DmxElement *> &flexes = e->Elems( "globalFlexControllers" );
	m.flexes.reserve( flexes.size() );
	for ( size_t i = 0; i < flexes.size(); ++i )
	{
		if ( flexes[i] )
			m.flexes.push_back( std::make_pair( flexes[i]->name, flexes[i]->Float( "flexWeight" ) ) );
	}
}

} // namespace sfm
