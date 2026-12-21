//========= Custom Source Filmmaker ============//
//
// Purpose: Reader/writer for DMX documents (the container SFM sessions use).
//          Deliberately has no engine or tier0/tier1 dependencies so that it can
//          be built and tested on its own (see src/sfm/tests).
//
//          Reads  binary encodings 1-5 and keyvalues2.
//          Writes binary 5 (what Source Filmmaker itself writes) and keyvalues2.
//
//==============================================//
#ifndef SFM_DMX_H
#define SFM_DMX_H

#include <stdint.h>
#include <deque>
#include <string>
#include <vector>

namespace sfm
{

// What Source Filmmaker (2015-01-09 ifm.dll) writes. It refuses to open anything newer.
enum { SFM_SESSION_VERSION = 20 };

enum DmxType
{
	DMX_UNKNOWN = 0,

	// On-disk ids. Array types are the same id + DMX_ARRAY_OFFSET.
	DMX_ELEMENT = 1,
	DMX_INT,
	DMX_FLOAT,
	DMX_BOOL,
	DMX_STRING,
	DMX_BINARY,
	DMX_TIME,		// int, tenths of a millisecond
	DMX_COLOR,
	DMX_VECTOR2,
	DMX_VECTOR3,
	DMX_VECTOR4,
	DMX_QANGLE,
	DMX_QUATERNION,	// x y z w
	DMX_MATRIX,

	DMX_ARRAY_OFFSET = 14,
	DMX_LAST = DMX_MATRIX + DMX_ARRAY_OFFSET,
};

struct DmxGuid
{
	uint8_t b[16];

	DmxGuid();						// all zero
	static DmxGuid Create();		// random, version 4
	bool operator==( const DmxGuid &o ) const;
	bool operator<( const DmxGuid &o ) const;
	std::string ToString() const;
	bool FromString( const char *psz );
};

class DmxElement;

// One attribute. Single values are stored as arrays of length 1, so callers can treat
// both the same way. Which storage is used depends on the base type:
//   ints:    int, bool, time, color (4 per value)
//   floats:  float, vector2/3/4, qangle, quaternion, matrix
//   strings: string, binary
//   elems:   element (NULL is a valid value)
class DmxAttr
{
public:
	DmxAttr() : type( DMX_UNKNOWN ) {}

	std::string name;
	int type;

	std::vector<int32_t>		ints;
	std::vector<float>			floats;
	std::vector<std::string>	strings;
	std::vector<DmxElement *>	elems;

	bool	IsArray() const		{ return type > DMX_ARRAY_OFFSET; }
	int		BaseType() const	{ return IsArray() ? type - DMX_ARRAY_OFFSET : type; }
	int		Count() const;

	static int Components( int nBaseType );			// numbers per value, 0 for strings/elements
	static bool UsesFloats( int nBaseType );
	static const char *TypeName( int nType );		// "vector3_array" etc.
	static int TypeFromName( const char *psz );		// DMX_UNKNOWN if not known
};

class DmxElement
{
public:
	std::string type;
	std::string name;
	DmxGuid		id;

	// Set for references to elements that live in another file. They have an id and nothing else.
	bool		external;

	// deque: pointers to attributes stay valid when more are added
	std::deque<DmxAttr> attrs;

	DmxElement() : external( false ) {}

	DmxAttr			*Find( const char *pszName );
	const DmxAttr	*Find( const char *pszName ) const;

	// Finds or creates. An existing attribute of another type is reset to the new type.
	DmxAttr			*Get( const char *pszName, int nType );

	// Typed reads that fall back to a default when missing or of another type
	int				Int( const char *pszName, int nDefault = 0 ) const;
	float			Float( const char *pszName, float flDefault = 0.0f ) const;
	bool			Bool( const char *pszName, bool bDefault = false ) const;
	std::string		Str( const char *pszName, const char *pszDefault = "" ) const;
	DmxElement		*Elem( const char *pszName ) const;
	const std::vector<DmxElement *> &Elems( const char *pszName ) const;
	bool			Vec( const char *pszName, float *pOut, int nCount ) const;

	void			SetInt( const char *pszName, int n );
	void			SetFloat( const char *pszName, float fl );
	void			SetBool( const char *pszName, bool b );
	void			SetTime( const char *pszName, int nTenthsOfMS );
	void			SetStr( const char *pszName, const std::string &s );
	void			SetElem( const char *pszName, DmxElement *p );
	void			SetVec( const char *pszName, int nType, const float *p );
	void			SetColor( const char *pszName, int r, int g, int b, int a );
	DmxAttr			*Array( const char *pszName, int nBaseType );
	void			Append( const char *pszName, DmxElement *p );
};

class DmxDocument
{
public:
	DmxDocument() : root( NULL ), formatVersion( SFM_SESSION_VERSION ), format( "sfm_session" ) {}

	DmxElement	*root;
	int			formatVersion;
	std::string	format;

	DmxElement	*Create( const char *pszType, const std::string &name );
	size_t		ElementCount() const { return m_elements.size(); }
	DmxElement	*ElementAt( size_t i ) { return &m_elements[i]; }

	// Both return false and set error on failure; the document is then empty.
	bool		Load( const void *pData, size_t nSize );
	bool		LoadFile( const char *pszPath );

	// Only elements reachable from the root are written.
	void		SaveBinary( std::string &out ) const;
	void		SaveKeyValues2( std::string &out ) const;
	bool		SaveFile( const char *pszPath, bool bText = false );

	std::string	error;

private:
	DmxDocument( const DmxDocument & );
	DmxDocument &operator=( const DmxDocument & );

	void		Clear();
	void		CollectReachable( std::vector<DmxElement *> &out ) const;

	std::deque<DmxElement> m_elements;		// deque: element pointers never move

	friend class BinaryReader;
	friend class TextReader;
};

} // namespace sfm

#endif // SFM_DMX_H
