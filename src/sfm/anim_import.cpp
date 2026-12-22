//========= Custom Source Filmmaker ============//
//
// Purpose: Reads skeletal animation from SMD and DMX files
//
//==============================================//
#include "session.h"
#include "session_internal.h"

#include <stdlib.h>
#include <string.h>
#include <set>

namespace sfm
{

static Quat FromRadians( float x, float y, float z )
{
	Quat qx( sinf( x * 0.5f ), 0, 0, cosf( x * 0.5f ) ), qy( 0, sinf( y * 0.5f ), 0, cosf( y * 0.5f ) ), qz( 0, 0, sinf( z * 0.5f ), cosf( z * 0.5f ) );
	return Normalized( QuatMul( qz, QuatMul( qy, qx ) ) );
}

bool AnimClip::LoadSmd( const char *pText, size_t nSize, float flFps, std::string &error )
{
	*this = AnimClip();
	std::string text( pText, nSize );		// ends with a zero that way
	enum { NONE, NODES, SKELETON } section = NONE;
	std::vector<int> parents;
	std::map<int, int> index;				// ids in the file need not start at 0
	int nFirst = 0;

	const char *p = text.c_str();
	while ( *p )
	{
		const char *pEnd = strchr( p, '\n' );
		std::string line( p, pEnd ? pEnd - p : strlen( p ) );
		p = pEnd ? pEnd + 1 : p + strlen( p );
		size_t a = line.find_first_not_of( " \t\r" );
		if ( a == std::string::npos || line[a] == '/' || line[a] == '#' || line[a] == ';' )
			continue;
		line = line.substr( a, line.find_last_not_of( " \t\r" ) - a + 1 );
		if ( line == "nodes" )
			section = NODES;
		else if ( line == "skeleton" )
			section = SKELETON;
		else if ( line == "end" || line == "triangles" || line == "vertexanimation" )
		{
			if ( line != "end" )
				break;
			section = NONE;
		}
		else if ( section == NODES )
		{
			size_t q1 = line.find( '"' ), q2 = line.rfind( '"' );
			if ( q1 == std::string::npos || q2 == q1 )
				continue;
			index[ atoi( line.c_str() ) ] = (int)bones.size();
			bones.push_back( line.substr( q1 + 1, q2 - q1 - 1 ) );
			parents.push_back( atoi( line.c_str() + q2 + 1 ) );
		}
		else if ( section == SKELETON && line.compare( 0, 4, "time" ) == 0 )
		{
			int nFrame = atoi( line.c_str() + 4 );
			if ( times.empty() )
				nFirst = nFrame;
			int t = (int)( (double)( nFrame - nFirst ) * TIME_UNITS_PER_SECOND / ( flFps > 0.0f ? flFps : 30.0f ) + 0.5 );
			if ( !times.empty() && t <= times.back() )
			{
				error = "The frames aren't in order";
				return false;
			}
			if ( times.size() > 200000 )
				break;
			// Bones that a frame leaves out stay as they were
			std::vector<Transform> pose = poses.empty() ? std::vector<Transform>( bones.size() ) : poses.back();
			times.push_back( t );
			poses.push_back( pose );
		}
		else if ( section == SKELETON && !poses.empty() )
		{
			char *q;
			long id = strtol( line.c_str(), &q, 10 );
			std::map<int, int>::iterator it = index.find( (int)id );
			if ( it == index.end() )
				continue;
			float v[6] = { 0, 0, 0, 0, 0, 0 };
			for ( int i = 0; i < 6; ++i )
				v[i] = (float)strtod( q, &q );
			Transform x;
			x.pos = Vec3( v[0], v[1], v[2] );
			x.rot = FromRadians( v[3], v[4], v[5] );
			if ( parents[ it->second ] < 0 )
			{
				// SMD files face another way than models in the game; the model compiler turns them by 90 degrees
				Transform turn;
				turn.rot = FromRadians( 0, 0, 1.57079632679f );
				x = Concat( turn, x );
			}
			poses.back()[ it->second ] = x;
		}
	}
	if ( bones.empty() || times.empty() )
	{
		error = "There is no animation in this file";
		return false;
	}
	return true;
}

bool AnimClip::LoadDmx( const void *pData, size_t nSize, std::string &error )
{
	*this = AnimClip();
	DmxDocument doc;
	if ( !doc.Load( pData, nSize ) )
	{
		error = doc.error;
		return false;
	}

	// All channels that move transforms, whatever they are in
	struct Source { const DmxAttr *times, *values, *curves; TimeFrame clip; };
	std::map<std::string, int> index;
	std::vector<const DmxElement *> transforms;
	std::vector< std::pair<Source, Source> > sources;
	std::set<int> all;
	for ( size_t i = 0; i < doc.ElementCount(); ++i )
	{
		const DmxElement *clip = doc.ElementAt( i );
		if ( clip->type != "DmeChannelsClip" )
			continue;
		TimeFrame tf( clip );
		const std::vector<DmxElement *> &channels = clip->Elems( "channels" );
		for ( size_t c = 0; c < channels.size(); ++c )
		{
			const DmxElement *to = channels[c] ? channels[c]->Elem( "toElement" ) : NULL, *log = channels[c] ? channels[c]->Elem( "log" ) : NULL;
			if ( !to || !log || to->type != "DmeTransform" || log->Elems( "layers" ).empty() || !log->Elems( "layers" ).back() )
				continue;
			std::string attr = channels[c]->Str( "toAttribute" );
			bool bRot = attr == "orientation";
			const DmxElement *layer = log->Elems( "layers" ).back();
			Source s;
			s.clip = tf;
			s.times = layer->Find( "times" );
			s.values = layer->Find( "values" );
			s.curves = log->Elem( "curveinfo" ) ? layer->Find( "curvetypes" ) : NULL;
			if ( s.curves && s.curves->type != DMX_INT + DMX_ARRAY_OFFSET )
				s.curves = NULL;
			if ( ( !bRot && attr != "position" ) || !s.times || !s.values || s.times->type != DMX_TIME + DMX_ARRAY_OFFSET ||
				 s.values->type != ( bRot ? DMX_QUATERNION : DMX_VECTOR3 ) + DMX_ARRAY_OFFSET || s.times->ints.empty() || s.values->Count() < s.times->Count() ||
				 ( s.curves && s.curves->Count() < s.times->Count() ) )
				continue;
			std::string name = BoneName( to->name );
			if ( !index.count( name ) )
			{
				index[ name ] = (int)bones.size();
				bones.push_back( name );
				transforms.push_back( to );
				Source none = Source();
				sources.push_back( std::make_pair( none, none ) );
			}
			std::pair<Source, Source> &p = sources[ index[ name ] ];
			( bRot ? p.second : p.first ) = s;
			for ( size_t k = 0; k < s.times->ints.size(); ++k )
				all.insert( tf.start + (int)( ( s.times->ints[k] - tf.offset ) / ( tf.scale != 0.0f ? tf.scale : 1.0f ) ) );
		}
	}
	if ( bones.empty() )
	{
		error = "There is no skeletal animation in this file";
		return false;
	}
	int nFirst = *all.begin();
	for ( std::set<int>::iterator it = all.begin(); it != all.end(); ++it )
	{
		std::vector<Transform> pose( bones.size() );
		for ( size_t b = 0; b < bones.size(); ++b )
		{
			pose[b] = ReadTransform( transforms[b] );
			const Source &p = sources[b].first, &r = sources[b].second;
			float v[4];
			if ( p.times )
			{
				SampleFloats( p.times, p.values, p.curves, p.clip.ToChild( *it ), v );
				pose[b].pos = Vec3( v[0], v[1], v[2] );
			}
			if ( r.times )
			{
				SampleFloats( r.times, r.values, r.curves, r.clip.ToChild( *it ), v );
				pose[b].rot = Normalized( Quat( v[0], v[1], v[2], v[3] ) );
			}
		}
		times.push_back( *it - nFirst );
		poses.push_back( pose );
	}
	return true;
}

} // namespace sfm
