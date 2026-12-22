//========= Custom Source Filmmaker ============//
//
// Purpose: Makes the mesh files (.vtx) of newer models readable for TF2's engine.
//
//==============================================//
#include "vtx.h"
#include <string.h>
#include <stdint.h>

namespace sfm
{
namespace
{
// Sizes in the file (packed)
enum
{
	HEADER = 36,
	BODYPART = 8,
	MODEL = 8,
	LOD = 12,
	MESH = 9,
	GROUP_OLD = 25,		// numVerts, vertOffset, numIndices, indexOffset, numStrips, stripOffset, flags
	GROUP_NEW = 33,		// the same and numTopologyIndices, topologyOffset
	STRIP = 27,
	VERTEX = 9,
	MAX_COUNT = 1 << 24,
};

struct Reader
{
	const unsigned char *p;
	size_t n;
	bool Int( int64_t at, int &v ) const
	{
		if ( at < 0 || (uint64_t)at + 4 > n )
			return false;
		int32_t x;
		memcpy( &x, p + at, 4 );
		v = x;
		return true;
	}
	// count entries of size each, starting at offset from base
	bool Range( int64_t base, int offset, int count, int size ) const
	{
		if ( count < 0 || count > MAX_COUNT )
			return false;
		int64_t from = base + offset;
		return from >= 0 && (uint64_t)from + (uint64_t)count * size <= n;
	}
};

struct Group { int64_t mesh, at; };

// Every strip group, if the file reads with groups of this size. Strips and their
// vertices and indices have to fit the group they are in.
bool Walk( const Reader &r, int nGroupSize, std::vector<Group> &groups, bool &bManyInAMesh )
{
	groups.clear();
	bManyInAMesh = false;
	int version, nBodyParts, nBodyPartOffset;
	if ( !r.Int( 0, version ) || version != 7 || !r.Int( 28, nBodyParts ) || !r.Int( 32, nBodyPartOffset ) )
		return false;
	if ( !r.Range( 0, nBodyPartOffset, nBodyParts, BODYPART ) )
		return false;
	for ( int b = 0; b < nBodyParts; ++b )
	{
		int64_t bp = nBodyPartOffset + (int64_t)b * BODYPART;
		int nModels, nModelOffset;
		if ( !r.Int( bp, nModels ) || !r.Int( bp + 4, nModelOffset ) || !r.Range( bp, nModelOffset, nModels, MODEL ) )
			return false;
		for ( int m = 0; m < nModels; ++m )
		{
			int64_t mp = bp + nModelOffset + (int64_t)m * MODEL;
			int nLods, nLodOffset;
			if ( !r.Int( mp, nLods ) || !r.Int( mp + 4, nLodOffset ) || !r.Range( mp, nLodOffset, nLods, LOD ) )
				return false;
			for ( int l = 0; l < nLods; ++l )
			{
				int64_t lp = mp + nLodOffset + (int64_t)l * LOD;
				int nMeshes, nMeshOffset;
				if ( !r.Int( lp, nMeshes ) || !r.Int( lp + 4, nMeshOffset ) || !r.Range( lp, nMeshOffset, nMeshes, MESH ) )
					return false;
				for ( int e = 0; e < nMeshes; ++e )
				{
					int64_t ep = lp + nMeshOffset + (int64_t)e * MESH;
					int nGroups, nGroupOffset;
					if ( !r.Int( ep, nGroups ) || !r.Int( ep + 4, nGroupOffset ) || !r.Range( ep, nGroupOffset, nGroups, nGroupSize ) )
						return false;
					bManyInAMesh |= nGroups > 1;
					for ( int g = 0; g < nGroups; ++g )
					{
						int64_t gp = ep + nGroupOffset + (int64_t)g * nGroupSize;
						int v[6];
						for ( int i = 0; i < 6; ++i )
						{
							if ( !r.Int( gp + 4 * i, v[i] ) )
								return false;
						}
						if ( !r.Range( gp, v[1], v[0], VERTEX ) || !r.Range( gp, v[3], v[2], 2 ) || !r.Range( gp, v[5], v[4], STRIP ) )
							return false;
						if ( nGroupSize == GROUP_NEW )
						{
							int nTopology, nTopologyOffset;
							if ( !r.Int( gp + 25, nTopology ) || !r.Int( gp + 29, nTopologyOffset ) || !r.Range( gp, nTopologyOffset, nTopology, 2 ) )
								return false;
						}
						for ( int s = 0; s < v[4]; ++s )
						{
							int64_t sp = gp + v[5] + (int64_t)s * STRIP;
							int nIndices, nIndexStart, nVerts, nVertStart;
							if ( !r.Int( sp, nIndices ) || !r.Int( sp + 4, nIndexStart ) || !r.Int( sp + 8, nVerts ) || !r.Int( sp + 12, nVertStart ) )
								return false;
							if ( nIndices < 0 || nIndexStart < 0 || (int64_t)nIndexStart + nIndices > v[2] ||
								 nVerts < 0 || nVertStart < 0 || (int64_t)nVertStart + nVerts > v[0] )
								return false;
						}
						Group grp = { ep, gp };
						groups.push_back( grp );
					}
				}
			}
		}
	}
	return true;
}

void PutInt( std::vector<unsigned char> &out, size_t at, int v )
{
	int32_t x = v;
	memcpy( &out[at], &x, 4 );
}
}

bool ConvertVtx( const void *pData, size_t nSize, bool bNewerModel, std::vector<unsigned char> &out )
{
	out.clear();
	if ( !pData || nSize < HEADER || nSize > 0x7fffffff )
		return false;
	Reader r = { (const unsigned char *)pData, nSize };
	std::vector<Group> groups, oldGroups;
	bool bManyNew, bManyOld;
	if ( !Walk( r, GROUP_NEW, groups, bManyNew ) )
		return false;
	bool bOldToo = Walk( r, GROUP_OLD, oldGroups, bManyOld );
	// With one group to a mesh the engine never steps past the first, and the longer
	// header reads right as it is
	if ( !bManyNew || ( bOldToo && !bNewerModel ) )
		return false;

	// The groups of each mesh go to the end of the file in the old size; everything
	// else stays where it is
	out.assign( r.p, r.p + nSize );
	size_t i = 0;
	while ( i < groups.size() )
	{
		int64_t mesh = groups[i].mesh;
		size_t nFirst = i;
		while ( i < groups.size() && groups[i].mesh == mesh )
			++i;
		while ( out.size() % 4 )
			out.push_back( 0 );
		size_t at = out.size();
		out.resize( at + ( i - nFirst ) * GROUP_OLD, 0 );
		PutInt( out, (size_t)mesh + 4, (int)( (int64_t)at - mesh ) );
		for ( size_t g = nFirst; g < i; ++g )
		{
			int64_t from = groups[g].at, to = (int64_t)( at + ( g - nFirst ) * GROUP_OLD );
			int v[6];
			for ( int k = 0; k < 6; ++k )
				r.Int( from + 4 * k, v[k] );
			for ( int k = 1; k < 6; k += 2 )
				v[k] = (int)( from + v[k] - to );		// offsets are from the header itself
			for ( int k = 0; k < 6; ++k )
				PutInt( out, (size_t)to + 4 * k, v[k] );
			out[ (size_t)to + 24 ] = r.p[ from + 24 ];	// flags
		}
	}
	return true;
}
}
