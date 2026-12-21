//========= Custom Source Filmmaker ============//
//
// Purpose: See vpk.h. The directory is a tree of strings: extension, folder, file.
//
//==============================================//
#include "vpk.h"
#include <stdint.h>
#include <string.h>

namespace sfm
{
static bool ReadString( const char *&p, const char *pEnd, std::string &out )
{
	const char *pZero = (const char *)memchr( p, 0, pEnd - p );
	if ( !pZero )
		return false;
	out.assign( p, pZero );
	p = pZero + 1;
	return true;
}

static uint32_t U32( const char *p )
{
	const unsigned char *u = (const unsigned char *)p;
	return u[0] | u[1] << 8 | u[2] << 16 | (uint32_t)u[3] << 24;
}

bool ListVpk( const void *pData, size_t nSize, const std::string &folder, const std::string &extension, std::vector<std::string> &files )
{
	const char *p = (const char *)pData;
	if ( nSize < 12 || U32( p ) != 0x55aa1234 )
		return false;
	uint32_t nVersion = U32( p + 4 );
	size_t nHeader = nVersion == 2 ? 28 : 12;
	if ( ( nVersion != 1 && nVersion != 2 ) || nSize < nHeader )
		return false;
	const char *pEnd = p + nSize;
	p += nHeader;

	std::string ext, dir, name;
	while ( ReadString( p, pEnd, ext ) && !ext.empty() )
	{
		while ( ReadString( p, pEnd, dir ) && !dir.empty() )
		{
			bool bWanted = ext == extension && dir.compare( 0, folder.size(), folder ) == 0 && ( dir.size() == folder.size() || dir[ folder.size() ] == '/' );
			while ( ReadString( p, pEnd, name ) && !name.empty() )
			{
				// checksum 4, bytes stored right here 2, archive 2, offset 4, length 4, end mark 2
				if ( pEnd - p < 18 )
					return true;
				size_t nInline = (unsigned char)p[4] | (unsigned char)p[5] << 8;
				p += 18;
				if ( (size_t)( pEnd - p ) < nInline )
					return true;
				p += nInline;
				if ( bWanted )
					files.push_back( dir + "/" + name + "." + ext );
			}
		}
	}
	return true;
}
}
