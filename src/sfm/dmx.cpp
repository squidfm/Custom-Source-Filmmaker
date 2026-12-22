//========= Custom Source Filmmaker ============//
//
// Purpose: Reader/writer for DMX documents. See dmx.h
//
//==============================================//
#include "dmx.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <map>
#include <random>
#include <unordered_map>

namespace sfm
{

//-----------------------------------------------------------------------------
// Guid
//-----------------------------------------------------------------------------
DmxGuid::DmxGuid()
{
	memset( b, 0, sizeof( b ) );
}

DmxGuid DmxGuid::Create()
{
	static std::random_device s_rd;
	DmxGuid g;
	for ( int i = 0; i < 16; i += 4 )
	{
		uint32_t n = (uint32_t)s_rd();
		memcpy( g.b + i, &n, 4 );
	}
	// Stored the way Windows stores a GUID: the first three fields are little endian.
	g.b[7] = ( g.b[7] & 0x0f ) | 0x40;
	g.b[8] = ( g.b[8] & 0x3f ) | 0x80;
	return g;
}

bool DmxGuid::operator==( const DmxGuid &o ) const { return memcmp( b, o.b, 16 ) == 0; }
bool DmxGuid::operator<( const DmxGuid &o ) const { return memcmp( b, o.b, 16 ) < 0; }

static const int s_GuidOrder[16] = { 3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15 };

std::string DmxGuid::ToString() const
{
	static const char hex[] = "0123456789abcdef";
	std::string s;
	for ( int i = 0; i < 16; ++i )
	{
		if ( i == 4 || i == 6 || i == 8 || i == 10 )
			s += '-';
		uint8_t v = b[ s_GuidOrder[i] ];
		s += hex[ v >> 4 ];
		s += hex[ v & 15 ];
	}
	return s;
}

static int HexDigit( char c )
{
	if ( c >= '0' && c <= '9' ) return c - '0';
	if ( c >= 'a' && c <= 'f' ) return c - 'a' + 10;
	if ( c >= 'A' && c <= 'F' ) return c - 'A' + 10;
	return -1;
}

bool DmxGuid::FromString( const char *psz )
{
	uint8_t out[16];
	int n = 0;
	while ( *psz )
	{
		if ( *psz == '-' || *psz == '{' || *psz == '}' )
		{
			++psz;
			continue;
		}
		int hi = HexDigit( psz[0] );
		int lo = hi < 0 ? -1 : HexDigit( psz[1] );
		if ( lo < 0 || n >= 16 )
			return false;
		out[ s_GuidOrder[n++] ] = (uint8_t)( hi * 16 + lo );
		psz += 2;
	}
	if ( n != 16 )
		return false;
	memcpy( b, out, 16 );
	return true;
}

//-----------------------------------------------------------------------------
// Attribute
//-----------------------------------------------------------------------------
int DmxAttr::Components( int nBaseType )
{
	switch ( nBaseType )
	{
	case DMX_INT: case DMX_FLOAT: case DMX_BOOL: case DMX_TIME:	return 1;
	case DMX_VECTOR2:											return 2;
	case DMX_VECTOR3: case DMX_QANGLE:							return 3;
	case DMX_COLOR: case DMX_VECTOR4: case DMX_QUATERNION:		return 4;
	case DMX_MATRIX:											return 16;
	}
	return 0;
}

bool DmxAttr::UsesFloats( int nBaseType )
{
	return nBaseType == DMX_FLOAT || ( nBaseType >= DMX_VECTOR2 && nBaseType <= DMX_MATRIX );
}

int DmxAttr::Count() const
{
	int nBase = BaseType();
	if ( nBase == DMX_ELEMENT )
		return (int)elems.size();
	if ( nBase == DMX_STRING || nBase == DMX_BINARY )
		return (int)strings.size();
	int nComp = Components( nBase );
	if ( !nComp )
		return 0;
	return (int)( ( UsesFloats( nBase ) ? floats.size() : ints.size() ) / nComp );
}

static const char *s_TypeNames[ DMX_ARRAY_OFFSET + 1 ] =
{
	"unknown", "element", "int", "float", "bool", "string", "binary", "time", "color",
	"vector2", "vector3", "vector4", "qangle", "quaternion", "matrix",
};

static const char *s_ArrayTypeNames[ DMX_ARRAY_OFFSET + 1 ] =
{
	"unknown", "element_array", "int_array", "float_array", "bool_array", "string_array", "binary_array",
	"time_array", "color_array", "vector2_array", "vector3_array", "vector4_array", "qangle_array",
	"quaternion_array", "matrix_array",
};

const char *DmxAttr::TypeName( int nType )
{
	if ( nType <= 0 || nType > DMX_LAST )
		return s_TypeNames[0];
	return nType > DMX_ARRAY_OFFSET ? s_ArrayTypeNames[ nType - DMX_ARRAY_OFFSET ] : s_TypeNames[ nType ];
}

int DmxAttr::TypeFromName( const char *psz )
{
	for ( int i = 1; i <= DMX_LAST; ++i )
	{
		if ( !strcmp( TypeName( i ), psz ) )
			return i;
	}
	return DMX_UNKNOWN;
}

//-----------------------------------------------------------------------------
// Element
//-----------------------------------------------------------------------------
DmxAttr *DmxElement::Find( const char *pszName )
{
	for ( size_t i = 0; i < attrs.size(); ++i )
	{
		if ( attrs[i].name == pszName )
			return &attrs[i];
	}
	return NULL;
}

const DmxAttr *DmxElement::Find( const char *pszName ) const
{
	return const_cast<DmxElement *>( this )->Find( pszName );
}

DmxAttr *DmxElement::Get( const char *pszName, int nType )
{
	DmxAttr *p = Find( pszName );
	if ( p && p->type == nType )
		return p;
	if ( !p )
	{
		attrs.push_back( DmxAttr() );
		p = &attrs.back();
		p->name = pszName;
	}
	p->type = nType;
	p->ints.clear();
	p->floats.clear();
	p->strings.clear();
	p->elems.clear();
	if ( !p->IsArray() )
	{
		int nBase = p->BaseType();
		if ( nBase == DMX_ELEMENT )
			p->elems.resize( 1, NULL );
		else if ( nBase == DMX_STRING || nBase == DMX_BINARY )
			p->strings.resize( 1 );
		else if ( DmxAttr::UsesFloats( nBase ) )
			p->floats.resize( DmxAttr::Components( nBase ), 0.0f );
		else
			p->ints.resize( DmxAttr::Components( nBase ), 0 );
	}
	return p;
}

int DmxElement::Int( const char *pszName, int nDefault ) const
{
	const DmxAttr *p = Find( pszName );
	return p && ( p->type == DMX_INT || p->type == DMX_TIME || p->type == DMX_BOOL ) ? p->ints[0] : nDefault;
}

float DmxElement::Float( const char *pszName, float flDefault ) const
{
	const DmxAttr *p = Find( pszName );
	return p && p->type == DMX_FLOAT ? p->floats[0] : flDefault;
}

bool DmxElement::Bool( const char *pszName, bool bDefault ) const
{
	const DmxAttr *p = Find( pszName );
	return p && ( p->type == DMX_BOOL || p->type == DMX_INT ) ? p->ints[0] != 0 : bDefault;
}

std::string DmxElement::Str( const char *pszName, const char *pszDefault ) const
{
	const DmxAttr *p = Find( pszName );
	return p && p->type == DMX_STRING ? p->strings[0] : std::string( pszDefault );
}

DmxElement *DmxElement::Elem( const char *pszName ) const
{
	const DmxAttr *p = Find( pszName );
	return p && p->type == DMX_ELEMENT ? p->elems[0] : NULL;
}

const std::vector<DmxElement *> &DmxElement::Elems( const char *pszName ) const
{
	static const std::vector<DmxElement *> s_empty;
	const DmxAttr *p = Find( pszName );
	return p && p->type == DMX_ELEMENT + DMX_ARRAY_OFFSET ? p->elems : s_empty;
}

bool DmxElement::Vec( const char *pszName, float *pOut, int nCount ) const
{
	const DmxAttr *p = Find( pszName );
	if ( !p || p->IsArray() || (int)p->floats.size() != nCount )
		return false;
	memcpy( pOut, &p->floats[0], nCount * sizeof( float ) );
	return true;
}

void DmxElement::SetInt( const char *n, int v )					{ Get( n, DMX_INT )->ints[0] = v; }
void DmxElement::SetFloat( const char *n, float v )				{ Get( n, DMX_FLOAT )->floats[0] = v; }
void DmxElement::SetBool( const char *n, bool v )				{ Get( n, DMX_BOOL )->ints[0] = v; }
void DmxElement::SetTime( const char *n, int v )				{ Get( n, DMX_TIME )->ints[0] = v; }
void DmxElement::SetStr( const char *n, const std::string &v )	{ Get( n, DMX_STRING )->strings[0] = v; }
void DmxElement::SetElem( const char *n, DmxElement *v )		{ Get( n, DMX_ELEMENT )->elems[0] = v; }

void DmxElement::SetVec( const char *n, int nType, const float *p )
{
	DmxAttr *a = Get( n, nType );
	memcpy( &a->floats[0], p, a->floats.size() * sizeof( float ) );
}

void DmxElement::SetColor( const char *n, int r, int g, int b, int a )
{
	DmxAttr *p = Get( n, DMX_COLOR );
	p->ints[0] = r; p->ints[1] = g; p->ints[2] = b; p->ints[3] = a;
}

DmxAttr *DmxElement::Array( const char *n, int nBaseType )
{
	return Get( n, nBaseType + DMX_ARRAY_OFFSET );
}

void DmxElement::Append( const char *n, DmxElement *p )
{
	Array( n, DMX_ELEMENT )->elems.push_back( p );
}

//-----------------------------------------------------------------------------
// Binary reader
//-----------------------------------------------------------------------------
class BinaryReader
{
public:
	BinaryReader( DmxDocument &doc, const uint8_t *p, size_t n, int nVersion )
		: m_doc( doc ), m_p( p ), m_end( p + n ), m_version( nVersion ), m_ok( true ) {}

	bool Read()
	{
		if ( m_version >= 2 )
		{
			int nStrings = m_version >= 4 ? I32() : I16();
			if ( !Fits( nStrings, 1 ) )
				return Fail( "bad string table" );
			m_strings.reserve( nStrings );
			for ( int i = 0; i < nStrings && m_ok; ++i )
				m_strings.push_back( Inline() );
		}

		int nElements = I32();
		if ( !Fits( nElements, 16 ) )
			return Fail( "bad element count" );

		for ( int i = 0; i < nElements && m_ok; ++i )
		{
			std::string type = TableString();
			std::string name = m_version >= 4 ? TableString() : Inline();
			DmxElement *e = m_doc.Create( type.c_str(), name );
			Bytes( e->id.b, 16 );
			m_index.push_back( e );
		}

		for ( int i = 0; i < nElements && m_ok; ++i )
		{
			int nAttrs = I32();
			if ( !Fits( nAttrs, 2 ) )
				return Fail( "bad attribute count" );
			for ( int j = 0; j < nAttrs && m_ok; ++j )
			{
				m_index[i]->attrs.push_back( DmxAttr() );
				ReadAttr( m_index[i]->attrs.back() );
			}
		}

		if ( !m_ok )
			return Fail( "unexpected end of file" );
		if ( nElements > 0 )
			m_doc.root = m_index[0];
		return true;
	}

private:
	bool Fail( const char *psz )
	{
		if ( m_doc.error.empty() )
			m_doc.error = psz;
		return m_ok = false;
	}

	// Rejects counts that could not possibly fit in the rest of the file before allocating for them
	bool Fits( int nCount, size_t nMinSize ) const
	{
		return m_ok && nCount >= 0 && (size_t)nCount <= (size_t)( m_end - m_p ) / nMinSize;
	}

	void Bytes( void *pOut, size_t n )
	{
		if ( !m_ok || (size_t)( m_end - m_p ) < n )
		{
			m_ok = false;
			memset( pOut, 0, n );
			return;
		}
		memcpy( pOut, m_p, n );
		m_p += n;
	}

	int I32()		{ int32_t v; Bytes( &v, 4 ); return v; }
	int I16()		{ uint16_t v; Bytes( &v, 2 ); return v; }
	int U8()		{ uint8_t v; Bytes( &v, 1 ); return v; }
	float F32()		{ float v; Bytes( &v, 4 ); return v; }

	std::string Inline()
	{
		const uint8_t *pNul = m_ok ? (const uint8_t *)memchr( m_p, 0, m_end - m_p ) : NULL;
		if ( !pNul )
		{
			m_ok = false;
			return std::string();
		}
		std::string s( (const char *)m_p, pNul - m_p );
		m_p = pNul + 1;
		return s;
	}

	std::string TableString()
	{
		if ( m_version < 2 )
			return Inline();
		int i = m_version >= 5 ? I32() : I16();
		if ( i < 0 || i >= (int)m_strings.size() )
		{
			m_ok = false;
			return std::string();
		}
		return m_strings[i];
	}

	DmxElement *Reference()
	{
		int i = I32();
		if ( i == -1 )
			return NULL;
		if ( i == -2 )
		{
			// element in another file, stored by id
			DmxGuid id;
			if ( !id.FromString( Inline().c_str() ) )
			{
				m_ok = false;
				return NULL;
			}
			DmxElement *e = m_doc.Create( "DmElement", "" );
			e->id = id;
			e->external = true;
			return e;
		}
		if ( i < 0 || i >= (int)m_index.size() )
		{
			m_ok = false;
			return NULL;
		}
		return m_index[i];
	}

	void ReadAttr( DmxAttr &a )
	{
		a.name = TableString();
		a.type = U8();
		if ( !m_ok || a.type <= 0 || a.type > DMX_LAST )
		{
			Fail( "unknown attribute type" );
			return;
		}

		int nBase = a.BaseType();
		int nCount = 1;
		if ( a.IsArray() )
		{
			nCount = I32();
			if ( !Fits( nCount, 1 ) )
			{
				Fail( "bad array length" );
				return;
			}
		}

		// Encodings 1 and 2 used id 7 for the long gone "objectid" type (a guid)
		if ( nBase == DMX_TIME && m_version < 3 )
		{
			uint8_t skip[16];
			for ( int i = 0; i < nCount && m_ok; ++i )
				Bytes( skip, 16 );
			a.type = DMX_STRING;
			a.strings.assign( 1, std::string() );
			return;
		}

		switch ( nBase )
		{
		case DMX_ELEMENT:
			a.elems.reserve( nCount );
			for ( int i = 0; i < nCount && m_ok; ++i )
				a.elems.push_back( Reference() );
			break;

		case DMX_STRING:
			for ( int i = 0; i < nCount && m_ok; ++i )
				a.strings.push_back( ( a.IsArray() || m_version < 4 ) ? Inline() : TableString() );
			break;

		case DMX_BINARY:
			for ( int i = 0; i < nCount && m_ok; ++i )
			{
				int n = I32();
				if ( !Fits( n, 1 ) )
				{
					Fail( "bad binary block" );
					return;
				}
				a.strings.push_back( std::string( (const char *)m_p, n ) );
				m_p += n;
			}
			break;

		case DMX_INT:
		case DMX_TIME:
			if ( !Fits( nCount, 4 ) )
			{
				m_ok = false;
				return;
			}
			a.ints.resize( nCount );
			if ( nCount )
				Bytes( &a.ints[0], nCount * 4 );
			break;

		case DMX_BOOL:
			for ( int i = 0; i < nCount && m_ok; ++i )
				a.ints.push_back( U8() != 0 );
			break;

		case DMX_COLOR:
			for ( int i = 0; i < nCount * 4 && m_ok; ++i )
				a.ints.push_back( U8() );
			break;

		default:
			{
				size_t nFloats = (size_t)nCount * DmxAttr::Components( nBase );
				if ( nFloats > (size_t)( m_end - m_p ) / 4 )
				{
					m_ok = false;
					return;
				}
				a.floats.resize( nFloats );
				if ( nFloats )
					Bytes( &a.floats[0], nFloats * 4 );
			}
			break;
		}
	}

	DmxDocument &m_doc;
	const uint8_t *m_p, *m_end;
	int m_version;
	bool m_ok;
	std::vector<std::string> m_strings;
	std::vector<DmxElement *> m_index;
};

//-----------------------------------------------------------------------------
// keyvalues2 reader
//-----------------------------------------------------------------------------
class TextReader
{
public:
	TextReader( DmxDocument &doc, const char *p, size_t n ) : m_doc( doc ), m_p( p ), m_end( p + n ), m_line( 1 ) {}

	bool Read()
	{
		std::string tok;
		for ( ;; )
		{
			int t = Next( tok );
			if ( t == 0 )
				break;
			if ( t != '"' )
				return Fail( "expected an element type" );
			std::string type = tok;
			if ( Next( tok ) != '{' )
				return Fail( "expected {" );
			DmxElement *e = Element( type, 0 );
			if ( !e )
				return false;
			if ( !m_doc.root )
				m_doc.root = e;
		}
		if ( !m_doc.root )
			return Fail( "no elements" );

		std::map<DmxGuid, DmxElement *> byId;
		for ( size_t i = 0; i < m_doc.m_elements.size(); ++i )
			byId[ m_doc.m_elements[i].id ] = &m_doc.m_elements[i];
		for ( size_t i = 0; i < m_fixups.size(); ++i )
		{
			const Fixup &f = m_fixups[i];
			std::map<DmxGuid, DmxElement *>::iterator it = byId.find( f.id );
			DmxElement *pTarget;
			if ( it != byId.end() )
			{
				pTarget = it->second;
			}
			else
			{
				pTarget = m_doc.Create( "DmElement", "" );
				pTarget->id = f.id;
				pTarget->external = true;
				byId[ f.id ] = pTarget;
			}
			f.attr->elems[ f.index ] = pTarget;
		}
		return true;
	}

private:
	struct Fixup { DmxAttr *attr; size_t index; DmxGuid id; };

	bool Fail( const char *psz )
	{
		if ( m_doc.error.empty() )
		{
			char buf[256];
			snprintf( buf, sizeof( buf ), "line %d: %s", m_line, psz );
			m_doc.error = buf;
		}
		return false;
	}

	// Returns 0 at the end, '"' for a string (in tok), or the punctuation character. -1 on a bad string.
	int Next( std::string &tok )
	{
		while ( m_p < m_end )
		{
			char c = *m_p;
			if ( c == '\n' )
				++m_line;
			if ( isspace( (unsigned char)c ) || c == '\0' )
			{
				++m_p;
				continue;
			}
			if ( c == '/' && m_p + 1 < m_end && m_p[1] == '/' )
			{
				while ( m_p < m_end && *m_p != '\n' )
					++m_p;
				continue;
			}
			++m_p;
			if ( c != '"' )
				return c;

			tok.clear();
			while ( m_p < m_end && *m_p != '"' )
			{
				if ( *m_p == '\n' )
					++m_line;
				if ( *m_p == '\\' && m_p + 1 < m_end )
				{
					++m_p;
					switch ( *m_p )
					{
					case 'n':	tok += '\n'; break;
					case 't':	tok += '\t'; break;
					case 'r':	tok += '\r'; break;
					case 'v':	tok += '\v'; break;
					case 'b':	tok += '\b'; break;
					case 'f':	tok += '\f'; break;
					case 'a':	tok += '\a'; break;
					default:	tok += *m_p; break;
					}
					++m_p;
					continue;
				}
				tok += *m_p++;
			}
			if ( m_p >= m_end )
				return -1;
			++m_p;
			return '"';
		}
		return 0;
	}

	DmxElement *Element( const std::string &type, int nDepth )
	{
		if ( nDepth > 512 )
		{
			Fail( "elements nested too deeply" );
			return NULL;
		}
		DmxElement *e = m_doc.Create( type.c_str(), "" );
		std::string name, typeName, value;
		for ( ;; )
		{
			int t = Next( name );
			if ( t == '}' )
				return e;
			if ( t != '"' || Next( typeName ) != '"' )
			{
				Fail( "expected an attribute" );
				return NULL;
			}

			if ( typeName == "elementid" )
			{
				if ( Next( value ) != '"' || !e->id.FromString( value.c_str() ) )
				{
					Fail( "bad element id" );
					return NULL;
				}
				continue;
			}

			int nType = DmxAttr::TypeFromName( typeName.c_str() );
			if ( name == "name" && nType == DMX_STRING )
			{
				if ( Next( e->name ) != '"' )
				{
					Fail( "bad element name" );
					return NULL;
				}
				continue;
			}

			e->attrs.push_back( DmxAttr() );
			DmxAttr &a = e->attrs.back();
			a.name = name;

			if ( nType == DMX_UNKNOWN )
			{
				// an inline element: "attribute" "DmeType" { ... }
				a.type = DMX_ELEMENT;
				if ( Next( value ) != '{' )
				{
					Fail( "unknown attribute type" );
					return NULL;
				}
				DmxElement *pChild = Element( typeName, nDepth + 1 );
				if ( !pChild )
					return NULL;
				a.elems.push_back( pChild );
				continue;
			}

			a.type = nType;
			if ( !a.IsArray() )
			{
				if ( Next( value ) != '"' || !Value( a, value ) )
				{
					Fail( "bad attribute value" );
					return NULL;
				}
				continue;
			}

			if ( Next( value ) != '[' )
			{
				Fail( "expected [" );
				return NULL;
			}
			for ( ;; )
			{
				t = Next( value );
				if ( t == ']' )
					break;
				if ( t == ',' )
					continue;
				if ( t != '"' )
				{
					Fail( "bad array" );
					return NULL;
				}
				if ( a.BaseType() == DMX_ELEMENT )
				{
					std::string itemType = value;
					t = Next( value );
					if ( t == '{' )
					{
						DmxElement *pChild = Element( itemType, nDepth + 1 );
						if ( !pChild )
							return NULL;
						a.elems.push_back( pChild );
						continue;
					}
					if ( t != '"' )
					{
						Fail( "bad element reference" );
						return NULL;
					}
				}
				if ( !Value( a, value ) )
				{
					Fail( "bad array value" );
					return NULL;
				}
			}
		}
	}

	bool Value( DmxAttr &a, const std::string &v )
	{
		int nBase = a.BaseType();
		switch ( nBase )
		{
		case DMX_ELEMENT:
			{
				a.elems.push_back( NULL );
				if ( v.empty() )
					return true;
				Fixup f;
				f.attr = &a;
				f.index = a.elems.size() - 1;
				if ( !f.id.FromString( v.c_str() ) )
					return false;
				m_fixups.push_back( f );
				return true;
			}

		case DMX_STRING:
			a.strings.push_back( v );
			return true;

		case DMX_BINARY:
			{
				std::string out;
				int hi = -1;
				for ( size_t i = 0; i < v.size(); ++i )
				{
					int d = HexDigit( v[i] );
					if ( d < 0 )
					{
						if ( isspace( (unsigned char)v[i] ) )
							continue;
						return false;
					}
					if ( hi < 0 )
						hi = d;
					else
					{
						out += (char)( hi * 16 + d );
						hi = -1;
					}
				}
				a.strings.push_back( out );
				return hi < 0;
			}

		case DMX_TIME:
			{
				double fl = strtod( v.c_str(), NULL ) * 10000.0;
				a.ints.push_back( (int32_t)( fl < 0 ? fl - 0.5 : fl + 0.5 ) );
				return true;
			}
		}

		int nComp = DmxAttr::Components( nBase );
		const char *p = v.c_str();
		for ( int i = 0; i < nComp; ++i )
		{
			char *pEnd;
			if ( DmxAttr::UsesFloats( nBase ) )
				a.floats.push_back( strtof( p, &pEnd ) );
			else
				a.ints.push_back( (int32_t)strtol( p, &pEnd, 10 ) );
			if ( pEnd == p )
				return false;
			p = pEnd;
		}
		return true;
	}

	DmxDocument &m_doc;
	const char *m_p, *m_end;
	int m_line;
	std::vector<Fixup> m_fixups;
};

//-----------------------------------------------------------------------------
// Document
//-----------------------------------------------------------------------------
DmxElement *DmxDocument::Create( const char *pszType, const std::string &name )
{
	m_elements.push_back( DmxElement() );
	DmxElement *e = &m_elements.back();
	e->type = pszType;
	e->name = name;
	e->id = DmxGuid::Create();
	return e;
}

void DmxDocument::Clear()
{
	m_elements.clear();
	root = NULL;
	error.clear();
}

bool DmxDocument::Load( const void *pData, size_t nSize )
{
	Clear();

	const char *p = (const char *)pData;
	const char *pEnd = p + nSize;

	// <!-- dmx encoding binary 5 format sfm_session 20 -->\n
	const char *pLine = nSize ? (const char *)memchr( p, '\n', nSize < 512 ? nSize : 512 ) : NULL;
	char encoding[64], fmt[64];
	int nEncodingVersion = 0, nFormatVersion = 0;
	if ( !pLine || sscanf( std::string( p, pLine - p ).c_str(), "<!-- dmx encoding %63s %d format %63s %d -->",
		encoding, &nEncodingVersion, fmt, &nFormatVersion ) != 4 )
	{
		error = "not a DMX file";
		return false;
	}
	p = pLine + 1;
	format = fmt;
	formatVersion = nFormatVersion;

	bool bOk = false;
	if ( !strcmp( encoding, "binary" ) )
	{
		if ( nEncodingVersion < 1 || nEncodingVersion > 5 )
		{
			error = "unsupported binary DMX version";
		}
		else
		{
			if ( p < pEnd && *p == '\0' )
				++p;
			bOk = BinaryReader( *this, (const uint8_t *)p, pEnd - p, nEncodingVersion ).Read();
		}
	}
	else if ( !strncmp( encoding, "keyvalues2", 10 ) )
	{
		bOk = TextReader( *this, p, pEnd - p ).Read();
	}
	else
	{
		error = "unsupported DMX encoding";
	}

	if ( bOk && !root )
	{
		error = "file has no elements";
		bOk = false;
	}
	if ( !bOk )
	{
		std::string e = error;
		Clear();
		error = e;
	}
	return bOk;
}

bool DmxDocument::LoadFile( const char *pszPath )
{
	FILE *fp = fopen( pszPath, "rb" );
	if ( !fp )
	{
		Clear();
		error = "can't open file";
		return false;
	}
	std::string data;
	char buf[65536];
	size_t n;
	while ( ( n = fread( buf, 1, sizeof( buf ), fp ) ) > 0 )
		data.append( buf, n );
	bool bReadError = ferror( fp ) != 0;
	fclose( fp );
	if ( bReadError )
	{
		Clear();
		error = "can't read file";
		return false;
	}
	return Load( data.data(), data.size() );
}

void DmxDocument::CollectReachable( std::vector<DmxElement *> &out ) const
{
	// Breadth first, iterative: sessions have parent chains long enough to overflow a recursive walk
	std::unordered_map<const DmxElement *, bool> seen;
	if ( !root )
		return;
	out.push_back( root );
	seen[ root ] = true;
	for ( size_t i = 0; i < out.size(); ++i )
	{
		DmxElement *e = out[i];
		for ( size_t a = 0; a < e->attrs.size(); ++a )
		{
			const std::vector<DmxElement *> &refs = e->attrs[a].elems;
			for ( size_t r = 0; r < refs.size(); ++r )
			{
				DmxElement *t = refs[r];
				if ( t && !t->external && !seen[ t ] )
				{
					seen[ t ] = true;
					out.push_back( t );
				}
			}
		}
	}
}

//-----------------------------------------------------------------------------
// Binary writer, encoding 5
//-----------------------------------------------------------------------------
namespace
{
struct StringTable
{
	std::unordered_map<std::string, int> index;
	std::vector<const std::string *> list;

	void Add( const std::string &s )
	{
		std::pair<std::unordered_map<std::string, int>::iterator, bool> r = index.insert( std::make_pair( s, (int)list.size() ) );
		if ( r.second )
			list.push_back( &r.first->first );
	}
};

void PutI32( std::string &o, int32_t v ) { o.append( (const char *)&v, 4 ); }
void PutStr( std::string &o, const std::string &s ) { o.append( s.c_str(), strlen( s.c_str() ) + 1 ); }
}

void DmxDocument::SaveBinary( std::string &out ) const
{
	std::vector<DmxElement *> list;
	CollectReachable( list );

	std::unordered_map<const DmxElement *, int> elemIndex;
	StringTable table;
	for ( size_t i = 0; i < list.size(); ++i )
	{
		const DmxElement *e = list[i];
		elemIndex[ e ] = (int)i;
		table.Add( e->type );
		table.Add( e->name );
		for ( size_t a = 0; a < e->attrs.size(); ++a )
		{
			table.Add( e->attrs[a].name );
			if ( e->attrs[a].type == DMX_STRING )
				table.Add( e->attrs[a].strings[0] );
		}
	}

	char header[256];
	snprintf( header, sizeof( header ), "<!-- dmx encoding binary 5 format %s %d -->\n", format.c_str(), formatVersion );
	out = header;
	out += '\0';

	PutI32( out, (int)table.list.size() );
	for ( size_t i = 0; i < table.list.size(); ++i )
		PutStr( out, *table.list[i] );

	PutI32( out, (int)list.size() );
	for ( size_t i = 0; i < list.size(); ++i )
	{
		PutI32( out, table.index[ list[i]->type ] );
		PutI32( out, table.index[ list[i]->name ] );
		out.append( (const char *)list[i]->id.b, 16 );
	}

	for ( size_t i = 0; i < list.size(); ++i )
	{
		const DmxElement *e = list[i];
		PutI32( out, (int)e->attrs.size() );
		for ( size_t n = 0; n < e->attrs.size(); ++n )
		{
			const DmxAttr &a = e->attrs[n];
			PutI32( out, table.index[ a.name ] );
			out += (char)a.type;
			if ( a.IsArray() )
				PutI32( out, a.Count() );

			int nBase = a.BaseType();
			if ( nBase == DMX_ELEMENT )
			{
				for ( size_t k = 0; k < a.elems.size(); ++k )
				{
					const DmxElement *t = a.elems[k];
					if ( !t )
						PutI32( out, -1 );
					else if ( t->external )
					{
						PutI32( out, -2 );
						PutStr( out, t->id.ToString() );
					}
					else
						PutI32( out, elemIndex[ t ] );
				}
			}
			else if ( nBase == DMX_STRING )
			{
				if ( a.IsArray() )
				{
					for ( size_t k = 0; k < a.strings.size(); ++k )
						PutStr( out, a.strings[k] );
				}
				else
					PutI32( out, table.index[ a.strings[0] ] );
			}
			else if ( nBase == DMX_BINARY )
			{
				for ( size_t k = 0; k < a.strings.size(); ++k )
				{
					PutI32( out, (int)a.strings[k].size() );
					out += a.strings[k];
				}
			}
			else if ( nBase == DMX_BOOL || nBase == DMX_COLOR )
			{
				for ( size_t k = 0; k < a.ints.size(); ++k )
					out += (char)a.ints[k];
			}
			else if ( DmxAttr::UsesFloats( nBase ) )
			{
				if ( !a.floats.empty() )
					out.append( (const char *)&a.floats[0], a.floats.size() * 4 );
			}
			else if ( !a.ints.empty() )
				out.append( (const char *)&a.ints[0], a.ints.size() * 4 );
		}
	}
}

//-----------------------------------------------------------------------------
// keyvalues2 writer. Elements used once are nested, shared ones go to the top level.
//-----------------------------------------------------------------------------
namespace
{
class TextWriter
{
public:
	TextWriter( std::string &out, std::unordered_map<const DmxElement *, int> &uses ) : m_out( out ), m_uses( uses ) {}

	void Element( const DmxElement *e, int nIndent )
	{
		Quote( e->type );
		m_out += '\n';
		Tabs( nIndent );
		m_out += "{\n";
		Tabs( nIndent + 1 );
		m_out += "\"id\" \"elementid\" \"" + e->id.ToString() + "\"\n";
		Tabs( nIndent + 1 );
		m_out += "\"name\" \"string\" ";
		Quote( e->name );
		m_out += '\n';
		for ( size_t i = 0; i < e->attrs.size(); ++i )
		{
			const DmxAttr &a = e->attrs[i];
			Tabs( nIndent + 1 );
			Quote( a.name );
			m_out += ' ';
			if ( a.type == DMX_ELEMENT && Nested( a.elems[0] ) )
			{
				Element( a.elems[0], nIndent + 1 );
				m_out += '\n';
				continue;
			}
			m_out += '"';
			m_out += DmxAttr::TypeName( a.type );
			m_out += '"';
			if ( !a.IsArray() )
			{
				m_out += ' ';
				Value( a, 0 );
				m_out += '\n';
				continue;
			}
			m_out += '\n';
			Tabs( nIndent + 1 );
			m_out += "[\n";
			int nCount = a.Count();
			for ( int k = 0; k < nCount; ++k )
			{
				Tabs( nIndent + 2 );
				if ( a.BaseType() == DMX_ELEMENT )
				{
					if ( Nested( a.elems[k] ) )
						Element( a.elems[k], nIndent + 2 );
					else
					{
						m_out += "\"element\" ";
						Value( a, k );
					}
				}
				else
					Value( a, k );
				m_out += k + 1 < nCount ? ",\n" : "\n";
			}
			Tabs( nIndent + 1 );
			m_out += "]\n";
		}
		Tabs( nIndent );
		m_out += '}';
	}

private:
	bool Nested( const DmxElement *e ) { return e && !e->external && m_uses[ e ] == 1; }
	void Tabs( int n ) { m_out.append( n, '\t' ); }

	void Quote( const std::string &s )
	{
		m_out += '"';
		for ( size_t i = 0; i < s.size(); ++i )
		{
			switch ( s[i] )
			{
			case '\n':	m_out += "\\n"; break;
			case '\t':	m_out += "\\t"; break;
			case '\r':	m_out += "\\r"; break;
			case '"':	m_out += "\\\""; break;
			case '\\':	m_out += "\\\\"; break;
			default:	m_out += s[i]; break;
			}
		}
		m_out += '"';
	}

	void Value( const DmxAttr &a, int k )
	{
		char buf[64];
		int nBase = a.BaseType();
		if ( nBase == DMX_ELEMENT )
		{
			m_out += '"';
			if ( a.elems[k] )
				m_out += a.elems[k]->id.ToString();
			m_out += '"';
			return;
		}
		if ( nBase == DMX_STRING )
		{
			Quote( a.strings[k] );
			return;
		}
		m_out += '"';
		if ( nBase == DMX_BINARY )
		{
			for ( size_t i = 0; i < a.strings[k].size(); ++i )
			{
				snprintf( buf, sizeof( buf ), "%02X", (uint8_t)a.strings[k][i] );
				m_out += buf;
			}
		}
		else if ( nBase == DMX_TIME )
		{
			snprintf( buf, sizeof( buf ), "%.4f", a.ints[k] / 10000.0 );
			m_out += buf;
		}
		else
		{
			int nComp = DmxAttr::Components( nBase );
			for ( int i = 0; i < nComp; ++i )
			{
				if ( DmxAttr::UsesFloats( nBase ) )
					snprintf( buf, sizeof( buf ), i ? " %.9g" : "%.9g", a.floats[ k * nComp + i ] );
				else
					snprintf( buf, sizeof( buf ), i ? " %d" : "%d", a.ints[ k * nComp + i ] );
				m_out += buf;
			}
		}
		m_out += '"';
	}

	std::string &m_out;
	std::unordered_map<const DmxElement *, int> &m_uses;
};
}

void DmxDocument::SaveKeyValues2( std::string &out ) const
{
	std::vector<DmxElement *> list;
	CollectReachable( list );

	std::unordered_map<const DmxElement *, int> uses;
	for ( size_t i = 0; i < list.size(); ++i )
	{
		for ( size_t a = 0; a < list[i]->attrs.size(); ++a )
		{
			const std::vector<DmxElement *> &refs = list[i]->attrs[a].elems;
			for ( size_t r = 0; r < refs.size(); ++r )
				++uses[ refs[r] ];
		}
	}
	if ( root )
		uses[ root ] = 2;	// always top level

	// An element used once by its own descendant would never be reached from the top level.
	// Walk the nesting the writer is going to use and pull whatever it misses up to the top.
	// Nesting deeper than readers allow is broken up the same way.
	std::unordered_map<const DmxElement *, bool> written;
	for ( size_t i = 0; i < list.size(); ++i )
	{
		if ( written[ list[i] ] )
			continue;
		uses[ list[i] ] = 2;
		std::vector< std::pair<const DmxElement *, int> > stack( 1, std::make_pair( (const DmxElement *)list[i], 0 ) );
		written[ list[i] ] = true;
		while ( !stack.empty() )
		{
			const DmxElement *e = stack.back().first;
			int nDepth = stack.back().second;
			stack.pop_back();
			for ( size_t a = 0; a < e->attrs.size(); ++a )
			{
				const std::vector<DmxElement *> &refs = e->attrs[a].elems;
				for ( size_t r = 0; r < refs.size(); ++r )
				{
					const DmxElement *t = refs[r];
					if ( !t || t->external || uses[ t ] != 1 )
						continue;
					if ( nDepth >= 200 )
					{
						uses[ t ] = 2;
						continue;
					}
					written[ t ] = true;
					stack.push_back( std::make_pair( t, nDepth + 1 ) );
				}
			}
		}
	}

	char header[256];
	snprintf( header, sizeof( header ), "<!-- dmx encoding keyvalues2 1 format %s %d -->\n", format.c_str(), formatVersion );
	out = header;
	TextWriter w( out, uses );
	for ( size_t i = 0; i < list.size(); ++i )
	{
		if ( uses[ list[i] ] != 1 )
		{
			w.Element( list[i], 0 );
			out += "\n\n";
		}
	}
}

bool DmxDocument::SaveFile( const char *pszPath, bool bText )
{
	std::string data;
	if ( bText )
		SaveKeyValues2( data );
	else
		SaveBinary( data );

	// Write next to the target first, so a crash or a full disk can't destroy the old session
	std::string tmp = std::string( pszPath ) + ".tmp";
	FILE *fp = fopen( tmp.c_str(), "wb" );
	if ( !fp )
	{
		error = "can't create file";
		return false;
	}
	bool bOk = fwrite( data.data(), 1, data.size(), fp ) == data.size();
	bOk = fclose( fp ) == 0 && bOk;
	if ( !bOk )
	{
		remove( tmp.c_str() );
		error = "can't write file (disk full?)";
		return false;
	}
#ifdef _WIN32
	remove( pszPath );		// rename() does not replace existing files on Windows
#endif
	if ( rename( tmp.c_str(), pszPath ) != 0 )
	{
		error = "can't replace the old file; the new session is in " + tmp;
		return false;
	}
	return true;
}

} // namespace sfm
