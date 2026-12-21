//========= Custom Source Filmmaker ============//
//
// Purpose: Changing animation: keys, curves and the motion editor's time selection.
//
//==============================================//
#include "session.h"
#include "session_internal.h"

#include <algorithm>

namespace sfm
{

// One step in the parts of the motion editor that need more keys than there are
enum { SAMPLE_STEP = TIME_UNITS_PER_SECOND / 24, MAX_NEW_KEYS = 20000 };

float TimeSelection::Weight( int t ) const
{
	if ( t < falloffIn || t > falloffOut )
		return 0.0f;
	float f = 1.0f;
	if ( t < holdIn )
		f = (float)( t - falloffIn ) / (float)( holdIn - falloffIn );
	else if ( t > holdOut )
		f = (float)( falloffOut - t ) / (float)( falloffOut - holdOut );
	return f * f * ( 3.0f - 2.0f * f );
}

const char *PresetName( int n )
{
	static const char *names[ PRESET_COUNT ] = { "Default", "Zero", "Half", "One", "Playhead", "In", "Out", "Smooth", "Jitter" };
	return n >= 0 && n < PRESET_COUNT ? names[n] : "";
}

//-----------------------------------------------------------------------------
// Logs
//-----------------------------------------------------------------------------
DmxElement *Session::ClipOf( int nShot, const DmxElement *pChannel ) const
{
	if ( m_clipsShot != nShot )
	{
		m_clips.clear();
		m_clipsShot = nShot;
		const std::vector<DmxElement *> &groups = m_shots[ nShot ].clip->Elems( "trackGroups" );
		for ( size_t g = 0; g < groups.size(); ++g )
		{
			if ( !groups[g] )
				continue;
			const std::vector<DmxElement *> &tracks = groups[g]->Elems( "tracks" );
			for ( size_t t = 0; t < tracks.size(); ++t )
			{
				if ( !tracks[t] )
					continue;
				const std::vector<DmxElement *> &clips = tracks[t]->Elems( "children" );
				for ( size_t c = 0; c < clips.size(); ++c )
				{
					if ( !IsType( clips[c], "DmeChannelsClip" ) )
						continue;
					const std::vector<DmxElement *> &channels = clips[c]->Elems( "channels" );
					for ( size_t k = 0; k < channels.size(); ++k )
					{
						if ( channels[k] )
							m_clips[ channels[k] ] = clips[c];
					}
				}
			}
		}
	}
	std::map<const DmxElement *, DmxElement *>::const_iterator it = m_clips.find( pChannel );
	return it != m_clips.end() ? it->second : NULL;
}

int Session::ToLogTime( int nShot, const DmxElement *pChannel, int nTime ) const
{
	return TimeFrame( ClipOf( nShot, pChannel ) ).ToChild( TimeFrame( m_shots[ nShot ].clip ).ToChild( nTime ) );
}

int Session::FromLogTime( int nShot, const DmxElement *pChannel, int nTime ) const
{
	return TimeFrame( m_shots[ nShot ].clip ).FromChild( TimeFrame( ClipOf( nShot, pChannel ) ).FromChild( nTime ) );
}

bool Session::GetLog( const DmxElement *pChannel, LogRef &log ) const
{
	DmxElement *pLog = pChannel ? pChannel->Elem( "log" ) : NULL;
	if ( !pLog || pLog->Elems( "layers" ).empty() || !pLog->Elems( "layers" ).back() )
		return false;
	log.layer = pLog->Elems( "layers" ).back();
	log.times = log.layer->Find( "times" );
	log.values = log.layer->Find( "values" );
	log.curves = pLog->Elem( "curveinfo" ) ? log.layer->Find( "curvetypes" ) : NULL;
	if ( !log.times || !log.values || log.times->type != DMX_TIME + DMX_ARRAY_OFFSET || !log.values->IsArray()
		|| !DmxAttr::UsesFloats( log.values->BaseType() ) || log.times->Count() != log.values->Count() )
		return false;
	if ( log.curves && log.curves->type != DMX_INT + DMX_ARRAY_OFFSET )
		log.curves = NULL;
	return true;
}

void Session::TouchLog( LogRef &log )
{
	Touch( log.times );
	Touch( log.values );
	if ( log.curves )
	{
		Touch( log.curves );
		log.curves->ints.resize( log.times->ints.size(), CURVE_DEFAULT );
	}
}

// Adds a key where the curve already is, or finds the one that's there
int Session::InsertKey( LogRef &log, int t )
{
	std::vector<int32_t> &times = log.times->ints;
	int i = (int)( std::lower_bound( times.begin(), times.end(), t ) - times.begin() );
	if ( i < (int)times.size() && times[i] == t )
		return i;
	int nComp = DmxAttr::Components( log.values->BaseType() );
	std::vector<float> v( nComp, 0.0f );
	if ( !times.empty() )
		SampleFloats( log.times, log.values, log.curves, t, &v[0] );
	else if ( log.values->BaseType() == DMX_QUATERNION )
		v[3] = 1.0f;
	times.insert( times.begin() + i, t );
	log.values->floats.insert( log.values->floats.begin() + i * nComp, v.begin(), v.end() );
	if ( log.curves )
	{
		int nMode = i > 0 ? log.curves->ints[ i - 1 ] : CURVE_DEFAULT;
		log.curves->ints.insert( log.curves->ints.begin() + i, nMode );
	}
	return i;
}

static bool Inside( const Shot &s, int t ) { return t >= s.start && t <= s.start + s.duration; }

bool Session::SetKey( int nShot, DmxElement *pTarget, const char *pszAttr, int nBaseType, int nTime, const float *pValue )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() || !pTarget || !Inside( m_shots[ nShot ], nTime ) )
		return false;
	const DmxAttr *pAttr = pTarget->Find( pszAttr );
	if ( !pAttr || pAttr->type != nBaseType )
		return false;

	BeginUndo( "Set key" );
	DmxElement *ch = FindOrCreateChannel( nShot, pTarget, pszAttr, nBaseType, pTarget->name );
	if ( ch && !ClipOf( nShot, ch ) )
		Attach();		// a new channel
	LogRef log;
	if ( !GetLog( ch, log ) || log.values->BaseType() != nBaseType || !ClipOf( nShot, ch ) )
	{
		EndUndo();
		return false;
	}
	TouchLog( log );
	int i = InsertKey( log, ToLogTime( nShot, ch, nTime ) );
	int nComp = DmxAttr::Components( nBaseType );
	std::copy( pValue, pValue + nComp, log.values->floats.begin() + i * nComp );
	EndUndo();
	return true;
}

bool Session::KeyTransform( int nShot, DmxElement *pTransform, int nTime, const Transform &t )
{
	const float p[3] = { t.pos.x, t.pos.y, t.pos.z };
	const float r[4] = { t.rot.x, t.rot.y, t.rot.z, t.rot.w };
	BeginUndo( "Set key" );
	bool bOk = SetKey( nShot, pTransform, "position", DMX_VECTOR3, nTime, p )
		&& SetKey( nShot, pTransform, "orientation", DMX_QUATERNION, nTime, r );
	EndUndo();
	return bOk;
}

bool Session::KeyFloat( int nShot, DmxElement *pTarget, const char *pszAttr, int nTime, float fl )
{
	return SetKey( nShot, pTarget, pszAttr, DMX_FLOAT, nTime, &fl );
}

static const Control *FindControl( const ControlGroup &g, const char *pszName )
{
	for ( size_t i = 0; i < g.controls.size(); ++i )
	{
		if ( g.controls[i].name == pszName )
			return &g.controls[i];
	}
	for ( size_t i = 0; i < g.children.size(); ++i )
	{
		const Control *c = FindControl( g.children[i], pszName );
		if ( c )
			return c;
	}
	return NULL;
}

// The slider that drives an attribute through an expression, and what its ends stand for
bool Session::FindSlider( int nShot, const DmxElement *pTarget, const char *pszName, Control &c, float &flLow, float &flHigh ) const
{
	std::vector<AnimSet> sets = AnimSets( nShot );
	for ( size_t i = 0; i < sets.size(); ++i )
	{
		const Control *f = sets[i].target == pTarget ? FindControl( sets[i].root, pszName ) : NULL;
		DmxElement *ch = f ? ControlChannel( nShot, *f, 0 ) : NULL;
		DmxElement *expr = ch ? ch->Elem( "toElement" ) : NULL;
		if ( !IsType( expr, "DmeExpressionOperator" ) || expr->Float( "hi" ) == expr->Float( "lo" ) )
			continue;
		c = *f;
		flLow = expr->Float( "lo" );
		flHigh = expr->Float( "hi" );
		return true;
	}
	return false;
}

// Keys a slider given in the units of what it drives
bool Session::SetSliderUnits( int nShot, const DmxElement *pTarget, const char *pszName, int nTime, float fl )
{
	Control c;
	float flLow, flHigh;
	if ( !FindSlider( nShot, pTarget, pszName, c, flLow, flHigh ) )
		return false;
	float f = ( fl - flLow ) / ( flHigh - flLow );
	return KeyControl( nShot, c, nTime, &f );
}

bool Session::KeyCamera( int nShot, int nTime, const Transform &t, float flFov )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() )
		return false;
	DmxElement *cam = m_shots[ nShot ].clip->Elem( "camera" );
	if ( !cam )
		return false;
	BeginUndo( "Key camera" );
	bool bOk = KeyTransform( nShot, cam->Elem( "transform" ), nTime, t );

	// The field of view normally sits behind a 0..1 slider
	bool bSlider = SetSliderUnits( nShot, cam, "fieldOfView", nTime, flFov );
	if ( !bSlider )
		bOk = KeyFloat( nShot, cam, "fieldOfView", nTime, flFov ) && bOk;
	EndUndo();
	return bOk;
}

//-----------------------------------------------------------------------------
// Controls
//-----------------------------------------------------------------------------
float Session::ControlValue( const Control &c, int nSide ) const
{
	const DmxElement *ch = ControlChannel( m_active, c, c.stereo ? nSide : 0 );
	const DmxElement *to = ch ? ch->Elem( "toElement" ) : NULL;
	if ( to )
		return to->Float( ch->Str( "toAttribute" ).c_str() );
	return c.element->Float( "value" );
}

Transform Session::ControlTransform( const Control &c ) const
{
	const DmxElement *ch = ControlChannel( m_active, c, 0 );
	if ( !ch )
		ch = ControlChannel( m_active, c, 1 );
	return ReadTransform( ch ? ch->Elem( "toElement" ) : NULL );
}

static float Unit( float f ) { return f < 0.0f ? 0.0f : ( f > 1.0f ? 1.0f : f ); }

bool Session::KeyControl( int nShot, const Control &c, int nTime, const float *pLeftRight )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() || c.isTransform )
		return false;
	BeginUndo( "Set key" );
	bool bOk = true;
	for ( int nSide = 0; nSide < ( c.stereo ? 2 : 1 ); ++nSide )
	{
		DmxElement *ch = ControlChannel( nShot, c, nSide );
		DmxElement *to = ch ? ch->Elem( "toElement" ) : NULL;
		float fl = Unit( pLeftRight[ nSide ] );
		bOk = to && SetKey( nShot, to, ch->Str( "toAttribute" ).c_str(), DMX_FLOAT, nTime, &fl ) && bOk;
	}
	EndUndo();
	return bOk;
}

bool Session::KeyControl( int nShot, const Control &c, int nTime, const Transform &t )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() || !c.isTransform )
		return false;
	DmxElement *ch = ControlChannel( nShot, c, 0 );
	return ch && KeyTransform( nShot, ch->Elem( "toElement" ), nTime, t );
}

//-----------------------------------------------------------------------------
// Motion editing
//-----------------------------------------------------------------------------
static Quat ReadQuat( const float *p ) { return Quat( p[0], p[1], p[2], p[3] ); }
static void WriteQuat( float *p, const Quat &q ) { p[0] = q.x; p[1] = q.y; p[2] = q.z; p[3] = q.w; }

static void Blend( float *pValue, const float *pTarget, float f, int nBaseType )
{
	if ( nBaseType == DMX_QUATERNION )
	{
		WriteQuat( pValue, QuatSlerp( ReadQuat( pValue ), ReadQuat( pTarget ), f ) );
		return;
	}
	for ( int i = 0, n = DmxAttr::Components( nBaseType ); i < n; ++i )
		pValue[i] += ( pTarget[i] - pValue[i] ) * f;
}

static TimeSelection ClampTo( const TimeSelection &sel, const Shot &s )
{
	int lo = s.start, hi = s.start + s.duration;
	TimeSelection r;
	r.falloffIn = std::min( std::max( sel.falloffIn, lo ), hi );
	r.holdIn = std::min( std::max( sel.holdIn, r.falloffIn ), hi );
	r.holdOut = std::min( std::max( sel.holdOut, r.holdIn ), hi );
	r.falloffOut = std::min( std::max( sel.falloffOut, r.holdOut ), hi );
	return r;
}

bool Session::Paint( int nShot, DmxElement *ch, const TimeSelection &selIn, const std::vector<float> &target, float flAmount, bool bOffset, int nPlayhead )
{
	LogRef log;
	if ( !GetLog( ch, log ) || !ClipOf( nShot, ch ) )
		return false;
	TimeSelection sel = ClampTo( selIn, m_shots[ nShot ] );
	int nBase = log.values->BaseType(), nComp = DmxAttr::Components( nBase );
	if ( (int)target.size() != nComp )
		return false;

	TouchLog( log );
	if ( log.times->ints.empty() )
	{
		// Without keys the object rests at its current value; make that explicit first
		const DmxElement *to = ch->Elem( "toElement" );
		const DmxAttr *pNow = to ? to->Find( ch->Str( "toAttribute" ).c_str() ) : NULL;
		int i = InsertKey( log, ToLogTime( nShot, ch, m_shots[ nShot ].start ) );
		if ( pNow && pNow->type == nBase )
			std::copy( pNow->floats.begin(), pNow->floats.end(), log.values->floats.begin() + i * nComp );
	}

	// What an offset has to add at the playhead
	std::vector<float> now( nComp );
	SampleFloats( log.times, log.values, log.curves, ToLogTime( nShot, ch, nPlayhead ), &now[0] );
	Quat delta;
	if ( bOffset && nBase == DMX_QUATERNION )
	{
		Quat n = Normalized( ReadQuat( &now[0] ) );
		delta = Normalized( QuatMul( ReadQuat( &target[0] ), Quat( -n.x, -n.y, -n.z, n.w ) ) );
	}

	// Keys where the strength changes, so that nothing outside the selection moves
	int nLast = -1;
	int points[4] = { sel.falloffIn, sel.holdIn, sel.holdOut, sel.falloffOut };
	int nNew = 0;
	std::vector<int> wanted;
	if ( sel.falloffIn > m_shots[ nShot ].start )
		wanted.push_back( sel.falloffIn - 1 );
	for ( int i = 0; i < 4; ++i )
		wanted.push_back( points[i] );
	if ( sel.falloffOut < m_shots[ nShot ].start + m_shots[ nShot ].duration )
		wanted.push_back( sel.falloffOut + 1 );
	if ( nPlayhead >= sel.falloffIn && nPlayhead <= sel.falloffOut )
		wanted.push_back( nPlayhead );
	for ( int part = 0; part < 4; part += 2 )
	{
		for ( int t = points[part] + SAMPLE_STEP; t < points[ part + 1 ] && nNew < MAX_NEW_KEYS; t += SAMPLE_STEP, ++nNew )
			wanted.push_back( t );
	}
	// Sample everything before inserting anything: a spline changes shape while keys are being added
	std::sort( wanted.begin(), wanted.end() );
	std::vector<int> logTimes;
	std::vector<float> samples;
	for ( size_t i = 0; i < wanted.size(); ++i )
	{
		int t = ToLogTime( nShot, ch, wanted[i] );
		if ( t == nLast || std::binary_search( log.times->ints.begin(), log.times->ints.end(), t ) )
			continue;
		nLast = t;
		std::vector<float> v( nComp );
		SampleFloats( log.times, log.values, log.curves, t, &v[0] );
		logTimes.push_back( t );
		samples.insert( samples.end(), v.begin(), v.end() );
	}
	for ( size_t i = 0; i < logTimes.size(); ++i )
	{
		int k = InsertKey( log, logTimes[i] );
		std::copy( samples.begin() + i * nComp, samples.begin() + ( i + 1 ) * nComp, log.values->floats.begin() + k * nComp );
	}

	for ( size_t i = 0; i < log.times->ints.size(); ++i )
	{
		float w = sel.Weight( FromLogTime( nShot, ch, log.times->ints[i] ) ) * flAmount;
		if ( w <= 0.0f )
			continue;
		float *v = &log.values->floats[ i * nComp ];
		if ( !bOffset )
			Blend( v, &target[0], w, nBase );
		else if ( nBase == DMX_QUATERNION )
		{
			float moved[4];
			WriteQuat( moved, Normalized( QuatMul( delta, ReadQuat( v ) ) ) );
			Blend( v, moved, w, nBase );
		}
		else
		{
			for ( int k = 0; k < nComp; ++k )
				v[k] += ( target[k] - now[k] ) * w;
		}
	}
	return true;
}

bool Session::Filter( int nShot, DmxElement *ch, const TimeSelection &selIn, int nPreset, float flAmount )
{
	LogRef log;
	if ( !GetLog( ch, log ) || !ClipOf( nShot, ch ) || log.times->ints.empty() )
		return false;
	TimeSelection sel = ClampTo( selIn, m_shots[ nShot ] );
	int nBase = log.values->BaseType(), nComp = DmxAttr::Components( nBase );
	TouchLog( log );

	// Work on evenly spaced samples of the selected part
	std::vector<int> times;
	for ( int t = sel.falloffIn; t <= sel.falloffOut && (int)times.size() < MAX_NEW_KEYS; t += SAMPLE_STEP )
		times.push_back( ToLogTime( nShot, ch, t ) );
	if ( times.back() != ToLogTime( nShot, ch, sel.falloffOut ) )
		times.push_back( ToLogTime( nShot, ch, sel.falloffOut ) );
	std::vector<float> old( times.size() * nComp ), out;
	for ( size_t i = 0; i < times.size(); ++i )
		SampleFloats( log.times, log.values, log.curves, times[i], &old[ i * nComp ] );
	out = old;

	unsigned int nSeed = 12345u + (unsigned int)times.front();
	for ( size_t i = 0; i < times.size(); ++i )
	{
		float w = sel.Weight( FromLogTime( nShot, ch, times[i] ) ) * flAmount;
		std::vector<float> v( old.begin() + i * nComp, old.begin() + ( i + 1 ) * nComp );
		if ( nPreset == PRESET_SMOOTH )
		{
			float n = 1.0f;
			for ( int d = -3; d <= 3; ++d )
			{
				int j = (int)i + d;
				if ( d == 0 || j < 0 || j >= (int)times.size() )
					continue;
				n += 1.0f;
				Blend( &v[0], &old[ j * nComp ], 1.0f / n, nBase );		// running average
			}
		}
		else
		{
			// Jitter: 2% on sliders, a unit on positions, a degree on rotations
			float r[4];
			for ( int k = 0; k < 4; ++k )
			{
				nSeed = nSeed * 1664525u + 1013904223u;
				r[k] = (float)( nSeed >> 16 ) / 32767.5f - 1.0f;
			}
			if ( nBase == DMX_QUATERNION )
				WriteQuat( &v[0], Normalized( QuatMul( EulerToQuat( Vec3( r[0], r[1], r[2] ) ), ReadQuat( &v[0] ) ) ) );
			else
			{
				for ( int k = 0; k < nComp && k < 4; ++k )
					v[k] = nBase == DMX_FLOAT ? Unit( v[k] + r[k] * 0.02f ) : v[k] + r[k];
			}
		}
		Blend( &out[ i * nComp ], &v[0], w, nBase );
	}

	// Replace the keys inside with the filtered samples
	int lo = (int)( std::lower_bound( log.times->ints.begin(), log.times->ints.end(), times.front() ) - log.times->ints.begin() );
	int hi = (int)( std::upper_bound( log.times->ints.begin(), log.times->ints.end(), times.back() ) - log.times->ints.begin() );
	log.times->ints.erase( log.times->ints.begin() + lo, log.times->ints.begin() + hi );
	log.values->floats.erase( log.values->floats.begin() + lo * nComp, log.values->floats.begin() + hi * nComp );
	log.times->ints.insert( log.times->ints.begin() + lo, times.begin(), times.end() );
	log.values->floats.insert( log.values->floats.begin() + lo * nComp, out.begin(), out.end() );
	if ( log.curves )
	{
		log.curves->ints.erase( log.curves->ints.begin() + lo, log.curves->ints.begin() + hi );
		log.curves->ints.insert( log.curves->ints.begin() + lo, times.size(), CURVE_DEFAULT );
	}
	return true;
}

bool Session::ApplyPreset( int nShot, const Control &c, const TimeSelection &sel, int nPreset, int nPlayhead, float flAmount )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() )
		return false;
	BeginUndo( PresetName( nPreset ) );
	bool bOk = false;
	for ( int nPart = 0; nPart < ( c.isTransform || c.stereo ? 2 : 1 ); ++nPart )
	{
		DmxElement *ch = ControlChannel( nShot, c, nPart );
		LogRef log;
		if ( !GetLog( ch, log ) || !ClipOf( nShot, ch ) )
			continue;
		if ( nPreset == PRESET_SMOOTH || nPreset == PRESET_JITTER )
		{
			bOk = Filter( nShot, ch, sel, nPreset, flAmount ) || bOk;
			continue;
		}

		int nBase = log.values->BaseType(), nComp = DmxAttr::Components( nBase );
		std::vector<float> target( nComp, 0.0f );
		if ( nPreset == PRESET_PLAYHEAD || nPreset == PRESET_IN || nPreset == PRESET_OUT )
		{
			if ( log.times->ints.empty() )
				continue;
			TimeSelection s = ClampTo( sel, m_shots[ nShot ] );
			int t = nPreset == PRESET_PLAYHEAD ? nPlayhead : ( nPreset == PRESET_IN ? s.falloffIn : s.falloffOut );
			SampleFloats( log.times, log.values, log.curves, ToLogTime( nShot, ch, t ), &target[0] );
		}
		else if ( nPreset == PRESET_DEFAULT || c.isTransform )
		{
			if ( nPreset == PRESET_HALF || nPreset == PRESET_ONE )
				continue;		// means nothing for a transform
			const DmxElement *pLog = ch->Elem( "log" );
			const DmxAttr *d = pLog->Find( "defaultvalue" );
			if ( nPreset == PRESET_DEFAULT && d && d->type == nBase )
				target = d->floats;
			else if ( nBase == DMX_QUATERNION )
				target[3] = 1.0f;
			else if ( nPreset == PRESET_DEFAULT )
				target.assign( nComp, c.element->Float( "defaultValue" ) );
		}
		else
			target[0] = nPreset == PRESET_ONE ? 1.0f : ( nPreset == PRESET_HALF ? 0.5f : 0.0f );
		bOk = Paint( nShot, ch, sel, target, flAmount, false, nPlayhead ) || bOk;
	}
	EndUndo();
	return bOk;
}

bool Session::SetControl( int nShot, const Control &c, const TimeSelection &sel, const float *pLeftRight, int nPlayhead )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() || c.isTransform )
		return false;
	BeginUndo( "Change slider" );
	bool bOk = true;
	for ( int nSide = 0; nSide < ( c.stereo ? 2 : 1 ); ++nSide )
		bOk = Paint( nShot, ControlChannel( nShot, c, nSide ), sel, std::vector<float>( 1, Unit( pLeftRight[ nSide ] ) ), 1.0f, false, nPlayhead ) && bOk;
	EndUndo();
	return bOk;
}

bool Session::SetControl( int nShot, const Control &c, const TimeSelection &sel, const Transform &t, int nPlayhead )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() || !c.isTransform )
		return false;
	const float p[3] = { t.pos.x, t.pos.y, t.pos.z };
	const float r[4] = { t.rot.x, t.rot.y, t.rot.z, t.rot.w };
	BeginUndo( "Move" );
	bool bOk = Paint( nShot, ControlChannel( nShot, c, 0 ), sel, std::vector<float>( p, p + 3 ), 1.0f, true, nPlayhead );
	bOk = Paint( nShot, ControlChannel( nShot, c, 1 ), sel, std::vector<float>( r, r + 4 ), 1.0f, true, nPlayhead ) && bOk;
	EndUndo();
	return bOk;
}

//-----------------------------------------------------------------------------
// Curves
//-----------------------------------------------------------------------------
std::vector<Curve> Session::Curves( int nShot, const Control &c )
{
	std::vector<Curve> out;
	if ( nShot < 0 || nShot >= (int)m_shots.size() )
		return out;
	static const char *names[2][3] = { { "Position X", "Position Y", "Position Z" }, { "Rotation X", "Rotation Y", "Rotation Z" } };
	for ( int nPart = 0; nPart < ( c.isTransform || c.stereo ? 2 : 1 ); ++nPart )
	{
		DmxElement *ch = ControlChannel( nShot, c, nPart );
		LogRef log;
		if ( !GetLog( ch, log ) || !ClipOf( nShot, ch ) )
			continue;
		for ( int i = 0; i < ( c.isTransform ? 3 : 1 ); ++i )
		{
			Curve v;
			v.channel = ch;
			v.component = i;
			v.isRotation = c.isTransform && nPart == 1;
			v.name = c.isTransform ? names[nPart][i] : ( c.stereo ? ( nPart ? "Right" : "Left" ) : "Value" );
			out.push_back( v );
		}
	}
	return out;
}

static float Component( const float *p, const Curve &c )
{
	if ( !c.isRotation )
		return p[ c.component ];
	Vec3 e = QuatToEuler( ReadQuat( p ) );
	return c.component == 0 ? e.x : ( c.component == 1 ? e.y : e.z );
}

static void SetComponent( float *p, const Curve &c, float fl )
{
	if ( !c.isRotation )
	{
		p[ c.component ] = fl;
		return;
	}
	Vec3 e = QuatToEuler( ReadQuat( p ) );
	( c.component == 0 ? e.x : ( c.component == 1 ? e.y : e.z ) ) = fl;
	WriteQuat( p, EulerToQuat( e ) );
}

std::vector<CurveKey> Session::Keys( int nShot, const Curve &c ) const
{
	std::vector<CurveKey> out;
	LogRef log;
	if ( !GetLog( c.channel, log ) )
		return out;
	int nComp = DmxAttr::Components( log.values->BaseType() );
	out.resize( log.times->ints.size() );
	for ( size_t i = 0; i < out.size(); ++i )
	{
		out[i].time = FromLogTime( nShot, c.channel, log.times->ints[i] );
		out[i].value = Component( &log.values->floats[ i * nComp ], c );
		int nCurve = log.curves && i < log.curves->ints.size() ? log.curves->ints[i] & 0xff : (int)CURVE_LINEAR;
		out[i].mode = nCurve == CURVE_HOLD ? CURVEMODE_STEP : ( nCurve == CURVE_DEFAULT || nCurve == CURVE_CATMULL_NX ? CURVEMODE_SPLINE : CURVEMODE_LINEAR );
	}
	return out;
}

float Session::CurveValue( int nShot, const Curve &c, int nTime ) const
{
	LogRef log;
	if ( !GetLog( c.channel, log ) )
		return 0.0f;
	float v[16] = { 0, 0, 0, 1 };
	if ( log.times->ints.empty() )
	{
		const DmxElement *to = c.channel->Elem( "toElement" );
		const DmxAttr *a = to ? to->Find( c.channel->Str( "toAttribute" ).c_str() ) : NULL;
		if ( a && a->floats.size() <= 16 )
			std::copy( a->floats.begin(), a->floats.end(), v );
	}
	else
		SampleFloats( log.times, log.values, log.curves, ToLogTime( nShot, c.channel, nTime ), v );
	return Component( v, c );
}

int Session::AddKey( int nShot, const Curve &c, int nTime )
{
	LogRef log;
	if ( !GetLog( c.channel, log ) || !Inside( m_shots[ nShot ], nTime ) )
		return -1;
	float fl = CurveValue( nShot, c, nTime );
	bool bEmpty = log.times->ints.empty();
	BeginUndo( "Add key" );
	TouchLog( log );
	int i = InsertKey( log, ToLogTime( nShot, c.channel, nTime ) );
	if ( bEmpty )
	{
		const DmxElement *to = c.channel->Elem( "toElement" );
		const DmxAttr *a = to ? to->Find( c.channel->Str( "toAttribute" ).c_str() ) : NULL;
		if ( a && a->floats.size() == log.values->floats.size() )
			log.values->floats = a->floats;
		SetComponent( &log.values->floats[0], c, fl );
	}
	EndUndo();
	return i;
}

int Session::MoveKey( int nShot, const Curve &c, int nKey, int nTime, float flValue )
{
	LogRef log;
	if ( !GetLog( c.channel, log ) || nKey < 0 || nKey >= log.times->Count() )
		return -1;
	const Shot &s = m_shots[ nShot ];
	nTime = std::min( std::max( nTime, s.start ), s.start + s.duration );
	int t = ToLogTime( nShot, c.channel, nTime );
	BeginUndo( "Move key" );
	TouchLog( log );
	// Keys keep their order
	std::vector<int32_t> &times = log.times->ints;
	if ( nKey > 0 )
		t = std::max( t, times[ nKey - 1 ] + 1 );
	if ( nKey + 1 < (int)times.size() )
		t = std::min( t, times[ nKey + 1 ] - 1 );
	times[ nKey ] = t;
	if ( log.values->BaseType() == DMX_FLOAT )
		flValue = Unit( flValue );
	SetComponent( &log.values->floats[ nKey * DmxAttr::Components( log.values->BaseType() ) ], c, flValue );
	EndUndo();
	return nKey;
}

bool Session::RemoveKey( int nShot, const Curve &c, int nKey )
{
	LogRef log;
	if ( nShot < 0 || !GetLog( c.channel, log ) || nKey < 0 || nKey >= log.times->Count() )
		return false;
	int nComp = DmxAttr::Components( log.values->BaseType() );
	BeginUndo( "Delete key" );
	TouchLog( log );
	log.times->ints.erase( log.times->ints.begin() + nKey );
	log.values->floats.erase( log.values->floats.begin() + nKey * nComp, log.values->floats.begin() + ( nKey + 1 ) * nComp );
	if ( log.curves )
		log.curves->ints.erase( log.curves->ints.begin() + nKey );
	EndUndo();
	return true;
}

bool Session::SetKeyMode( int nShot, const Curve &c, int nKey, int nMode )
{
	LogRef log;
	if ( nShot < 0 || !GetLog( c.channel, log ) || nKey < 0 || nKey >= log.times->Count() )
		return false;
	BeginUndo( "Change curve" );
	if ( !log.curves )
	{
		// Logs without curve information are linear all the way
		DmxElement *pLog = c.channel->Elem( "log" );
		std::string type = pLog->type;			// DmeFloatLog -> DmeFloatCurveInfo
		if ( type.size() > 3 )
			type = type.substr( 0, type.size() - 3 ) + "CurveInfo";
		Touch( pLog->Get( "curveinfo", DMX_ELEMENT ) );
		pLog->SetElem( "curveinfo", doc.Create( type.c_str(), pLog->name ) );
		DmxAttr *pTypes = log.layer->Get( "curvetypes", DMX_INT + DMX_ARRAY_OFFSET );
		Touch( pTypes );
		pTypes->ints.assign( log.times->ints.size(), CURVE_LINEAR | CURVE_LINEAR << 8 );
		log.curves = pTypes;
		Attach();
	}
	TouchLog( log );
	int n = nMode == CURVEMODE_STEP ? CURVE_HOLD : ( nMode == CURVEMODE_SPLINE ? CURVE_CATMULL_NX : CURVE_LINEAR );
	log.curves->ints[ nKey ] = n | n << 8;
	EndUndo();
	return true;
}

} // namespace sfm
