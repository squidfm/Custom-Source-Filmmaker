//========= Custom Source Filmmaker ============//
//
// Purpose: Runs the Python scripts people write for SFM. The language comes from
//          MicroPython, the modules they import are in script_api.py, and this is
//          what those are built on.
//
//==============================================//
#include "session.h"
#include "session_internal.h"
#include "micropython/port/sfm_script.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

namespace sfm
{

#include "script_api.inl"

//-----------------------------------------------------------------------------
// Python 2 to 3, as far as scripts for SFM need it: print, raise, except X, e,
// <>, dict methods, and tabs that count as 8 columns
//-----------------------------------------------------------------------------
static bool IsIdent( char c )	{ return c == '_' || ( c >= '0' && c <= '9' ) || ( c >= 'a' && c <= 'z' ) || ( c >= 'A' && c <= 'Z' ); }

namespace
{
class Converter
{
public:
	Converter( const std::string &s ) : m_s( s ), m_i( 0 ), m_line( true ) {}

	std::string Run()
	{
		while ( m_i < m_s.size() )
		{
			if ( m_line )
				Indentation();
			m_line = false;
			Statement();
		}
		return m_out;
	}

private:
	char At( size_t i ) const	{ return i < m_s.size() ? m_s[i] : 0; }

	void Indentation()
	{
		int nColumn = 0;
		while ( At( m_i ) == ' ' || At( m_i ) == '\t' || At( m_i ) == '\f' )
		{
			nColumn = At( m_i ) == '\t' ? ( nColumn / 8 + 1 ) * 8 : nColumn + 1;
			++m_i;
		}
		m_out.append( nColumn, ' ' );
	}

	std::string Word( size_t i ) const
	{
		size_t e = i;
		while ( IsIdent( At( e ) ) )
			++e;
		return m_s.substr( i, e - i );
	}

	// Copies a string or comment starting here. False if there is none.
	bool Literal( std::string &out )
	{
		size_t i = m_i;
		if ( At( i ) == '#' )
		{
			while ( At( m_i ) && At( m_i ) != '\n' )
				out += Clean( m_s[ m_i++ ] );
			return true;
		}
		bool bRaw = false;
		while ( strchr( "uUrRbB", At( i ) ) && At( i ) && i < m_i + 2 )
			bRaw = bRaw || At( i ) == 'r' || At( i ) == 'R', ++i;
		char q = At( i );
		if ( ( q != '"' && q != '\'' ) || ( i > m_i && m_i > 0 && IsIdent( m_s[ m_i - 1 ] ) ) )
			return false;
		bool bLong = At( i + 1 ) == q && At( i + 2 ) == q;
		if ( bRaw )
			out += 'r';
		out.append( bLong ? 3 : 1, q );
		i += bLong ? 3 : 1;
		while ( At( i ) )
		{
			if ( At( i ) == '\\' && At( i + 1 ) )
			{
				out += At( i++ );
				out += Clean( At( i++ ) );
			}
			else if ( At( i ) == q && ( !bLong || ( At( i + 1 ) == q && At( i + 2 ) == q ) ) )
			{
				out.append( bLong ? 3 : 1, q );
				i += bLong ? 3 : 1;
				break;
			}
			else if ( At( i ) == '\n' && !bLong )
				break;		// a mistake; let the interpreter complain
			else
				out += Clean( At( i++ ) );
		}
		m_i = i;
		return true;
	}

	static char Clean( char c )	{ return (unsigned char)c < 128 ? c : '?'; }

	// The rest of a statement: up to the end of the line or a semicolon outside of brackets
	std::string Rest( bool &bTrailingComma, int *pFirstComma = NULL )
	{
		std::string out;
		int nDepth = 0;
		bTrailingComma = false;
		if ( pFirstComma )
			*pFirstComma = -1;
		while ( m_i < m_s.size() )
		{
			char c = m_s[ m_i ];
			if ( c == '#' && nDepth == 0 )
				break;
			if ( Literal( out ) )
			{
				bTrailingComma = false;
				continue;
			}
			if ( c == '\\' && At( m_i + 1 ) == '\n' )
			{
				out += "\\\n";
				m_i += 2;
				continue;
			}
			if ( nDepth <= 0 && ( c == '\n' || c == ';' ) )
				break;
			if ( c == '(' || c == '[' || c == '{' )
				++nDepth;
			if ( c == ')' || c == ']' || c == '}' )
				--nDepth;
			if ( c == ',' && nDepth == 0 && pFirstComma && *pFirstComma < 0 )
				*pFirstComma = (int)out.size();
			if ( c != ' ' && c != '\t' )
				bTrailingComma = c == ',' && nDepth == 0;
			Token( out );
		}
		return out;
	}

	// One name, or one character of something else
	void Token( std::string &out )
	{
		char c = m_s[ m_i ];
		if ( IsIdent( c ) )
		{
			std::string w = Word( m_i );
			bool bMethod = m_i > 0 && m_s[ m_i - 1 ] == '.';
			m_i += w.size();
			if ( bMethod && ( w == "iteritems" || w == "itervalues" || w == "iterkeys" ) )
				w = w.substr( 4 );
			else if ( !bMethod && w.size() > 1 && c >= '0' && c <= '9' && ( w[ w.size() - 1 ] == 'L' || w[ w.size() - 1 ] == 'l' ) && w.compare( 0, 2, "0x" ) != 0 )
				w.resize( w.size() - 1 );		// 100L
			out += w;
			return;
		}
		if ( c == '<' && At( m_i + 1 ) == '>' )
		{
			out += "!=";
			m_i += 2;
			return;
		}
		++m_i;
		out += c == '\t' || c == '\f' ? ' ' : Clean( c );
	}

	static std::string Trim( const std::string &s )
	{
		size_t a = s.find_first_not_of( " \t" ), b = s.find_last_not_of( " \t" );
		return a == std::string::npos ? "" : s.substr( a, b - a + 1 );
	}

	// At the start of a statement, or behind a colon
	void Statement()
	{
		while ( At( m_i ) == ' ' || At( m_i ) == '\t' )
			m_out += ' ', ++m_i;
		std::string w = Word( m_i );
		size_t after = m_i + w.size();
		while ( At( after ) == ' ' || At( after ) == '\t' )
			++after;
		bool bComma;
		int nComma;
		if ( w == "print" && At( after ) != '=' && At( after ) != '.' )
		{
			m_i += 5;
			std::string r = Trim( Rest( bComma ) );
			if ( r.compare( 0, 2, ">>" ) == 0 )
				r = r.find( ',' ) == std::string::npos ? "" : r.substr( r.find( ',' ) + 1 );
			if ( bComma )
				r = r.substr( 0, r.rfind( ',' ) );
			m_out += "print(" + r + ( bComma ? ( r.empty() ? "end=' ')" : ", end=' ')" ) : ")" );
		}
		else if ( w == "raise" && At( after ) != '\n' && At( after ) != ';' && At( after ) != '#' && At( after ) )
		{
			m_i += 5;
			m_out += "raise _exc(" + Trim( Rest( bComma ) ) + ")";
		}
		else if ( w == "except" )
		{
			m_i += 6;
			size_t start = m_i;
			std::string r = Rest( bComma, &nComma );
			size_t colon = r.find( ':' );
			if ( nComma > 0 && (size_t)nComma < colon )
				r = r.substr( 0, nComma ) + " as" + r.substr( nComma + 1 );
			// Only up to the colon; the rest may be a statement
			size_t end = m_s.find( ':', start );
			colon = r.find( ':' );
			m_out += "except" + ( colon == std::string::npos ? r : r.substr( 0, colon + 1 ) );
			if ( end != std::string::npos && colon != std::string::npos )
				m_i = end + 1;
			return;
		}
		else if ( w == "exec" && At( after ) != '(' )
		{
			m_i += 4;
			m_out += "exec(" + Trim( Rest( bComma ) ) + ")";
		}

		// Everything else up to the next statement
		int nDepth = 0;
		bool bLambda = false;
		while ( m_i < m_s.size() )
		{
			if ( Literal( m_out ) )
				continue;
			char c = m_s[ m_i ];
			if ( c == '\\' && At( m_i + 1 ) == '\n' )
			{
				m_out += "\\\n";
				m_i += 2;
				continue;
			}
			if ( c == '(' || c == '[' || c == '{' )
				++nDepth;
			if ( c == ')' || c == ']' || c == '}' )
				--nDepth;
			if ( IsIdent( c ) && Word( m_i ) == "lambda" )
				bLambda = true;
			Token( m_out );
			if ( c == '\n' && nDepth <= 0 )
			{
				m_line = true;
				return;
			}
			if ( nDepth <= 0 && ( c == ';' || ( c == ':' && !bLambda ) ) )
				return;
		}
	}

	std::string	m_s, m_out;
	size_t		m_i;
	bool		m_line;
};
} // namespace

std::string ConvertPython2( const std::string &source )
{
	std::string s;
	size_t i = source.compare( 0, 3, "\xEF\xBB\xBF" ) == 0 ? 3 : 0;
	for ( ; i < source.size(); ++i )
	{
		if ( source[i] != '\r' )
			s += source[i];
		else if ( i + 1 >= source.size() || source[ i + 1 ] != '\n' )
			s += '\n';
	}
	s += '\n';
	return Converter( s ).Run();
}

//-----------------------------------------------------------------------------
// What script_api.py calls. Elements are numbers there.
//-----------------------------------------------------------------------------
class ScriptHost
{
public:
	typedef const sfm_value_t *Args;

	ScriptHost( Session &session, int nShot, int nTime, DmxElement *pSet, const std::vector<DmxElement *> &selected )
		: s( session ), shot( nShot ), time( nTime ), set( pSet ), sel( selected ), dirty( false ), rig( NULL ) {}

	Session &s;
	int shot, time;
	DmxElement *set;
	std::vector<DmxElement *> sel;
	bool dirty;				// elements changed that the session keeps an index of
	DmxElement *rig;
	Session::PrintFn print;
	void *user;

	std::vector<DmxElement *> elems;
	std::map<const DmxElement *, int> ids;
	std::string str, error;
	std::vector<double> nums;

	static const char *Call( void *pThis, const char *name, Args a, int n, sfm_value_t *r );
	static void Print( void *pThis, const char *psz, size_t n )
	{
		ScriptHost *h = (ScriptHost *)pThis;
		if ( h->print )
			h->print( h->user, psz, n );
	}

private:
	int Id( DmxElement *e )
	{
		if ( !e )
			return -1;
		std::map<const DmxElement *, int>::iterator it = ids.find( e );
		if ( it != ids.end() )
			return it->second;
		elems.push_back( e );
		return ids[e] = (int)elems.size() - 1;
	}
	DmxElement *Elem( const sfm_value_t &v ) const	{ return v.i >= 0 && v.i < (long long)elems.size() ? elems[ (size_t)v.i ] : NULL; }
	std::vector<DmxElement *> List( const sfm_value_t &v ) const
	{
		std::vector<DmxElement *> out;
		for ( size_t i = 0; i < v.count; ++i )
		{
			if ( v.v[i] >= 0 && v.v[i] < elems.size() )
				out.push_back( elems[ (size_t)v.v[i] ] );
		}
		return out;
	}
	static std::string Str( const sfm_value_t &v )	{ return std::string( v.s ? v.s : "", v.s ? v.count : 0 ); }
	static Transform Xform( const sfm_value_t &v )
	{
		Transform t;
		if ( v.count >= 7 )
		{
			t.pos = Vec3( (float)v.v[0], (float)v.v[1], (float)v.v[2] );
			t.rot = Normalized( Quat( (float)v.v[3], (float)v.v[4], (float)v.v[5], (float)v.v[6] ) );
		}
		return t;
	}

	void Int( sfm_value_t *r, long long i )			{ r->type = 'i'; r->i = i; }
	void Bool( sfm_value_t *r, bool b )				{ r->type = 'b'; r->i = b; }
	void Float( sfm_value_t *r, double f )			{ r->type = 'f'; r->f = f; }
	void String( sfm_value_t *r, const std::string &x )	{ str = x; r->type = 's'; r->s = str.c_str(); r->count = str.size(); }
	void Nums( sfm_value_t *r )						{ r->type = 'v'; nums.reserve( 1 ); r->count = nums.size(); r->v = nums.data(); }
	void Xform( sfm_value_t *r, const Transform &t )
	{
		const double v[7] = { t.pos.x, t.pos.y, t.pos.z, t.rot.x, t.rot.y, t.rot.z, t.rot.w };
		nums.assign( v, v + 7 );
		Nums( r );
	}
	void Ids( sfm_value_t *r, const std::vector<DmxElement *> &l )
	{
		nums.clear();
		for ( size_t i = 0; i < l.size(); ++i )
			nums.push_back( Id( l[i] ) );
		Nums( r );
	}

	// Before anything that needs the session's own view of its elements
	void Sync()
	{
		if ( dirty )
		{
			dirty = false;
			s.Attach();
		}
		s.m_active = shot;
	}

	DmxElement *Clip() const { return s.m_shots[ shot ].clip; }
	DmxElement *SetOf( DmxElement *pDag );
	void Get( const DmxAttr *a, int i, sfm_value_t *r );
	bool Put( DmxAttr *a, int i, const sfm_value_t &v );
	DmxElement *New( const std::string &type, const std::string &name );
	bool Run( const std::string &f, Args a, int n, sfm_value_t *r );
};

const char *ScriptHost::Call( void *pThis, const char *name, Args a, int n, sfm_value_t *r )
{
	ScriptHost *h = (ScriptHost *)pThis;
	h->error.clear();
	try
	{
		if ( !h->Run( name, a, n, r ) && h->error.empty() )
			h->error = std::string( name ) + " failed";
	}
	catch ( const std::exception &e )
	{
		h->error = e.what();
	}
	return h->error.empty() ? NULL : h->error.c_str();
}

void ScriptHost::Get( const DmxAttr *a, int i, sfm_value_t *r )
{
	int t = a->BaseType(), nComp = DmxAttr::Components( t );
	switch ( t )
	{
	case DMX_ELEMENT:	Int( r, Id( a->elems[i] ) ); return;
	case DMX_STRING:
	case DMX_BINARY:	String( r, a->strings[i] ); return;
	case DMX_INT:
	case DMX_TIME:		Int( r, a->ints[i] ); return;
	case DMX_BOOL:		Bool( r, a->ints[i] != 0 ); return;
	case DMX_FLOAT:		Float( r, a->floats[i] ); return;
	}
	nums.clear();
	for ( int k = 0; k < nComp; ++k )
		nums.push_back( DmxAttr::UsesFloats( t ) ? a->floats[ i * nComp + k ] : a->ints[ i * nComp + k ] );
	Nums( r );
}

bool ScriptHost::Put( DmxAttr *a, int i, const sfm_value_t &v )
{
	int t = a->BaseType(), nComp = DmxAttr::Components( t );
	if ( t == DMX_ELEMENT )
		a->elems[i] = Elem( v );
	else if ( t == DMX_STRING || t == DMX_BINARY )
		a->strings[i] = Str( v );
	else if ( nComp == 1 && v.type != 'v' && v.type != 's' )
	{
		if ( DmxAttr::UsesFloats( t ) )
			a->floats[i] = (float)v.f;
		else
			a->ints[i] = t == DMX_BOOL ? v.i != 0 : (int)v.i;
	}
	else if ( v.type == 'v' && (int)v.count >= nComp )
	{
		for ( int k = 0; k < nComp; ++k )
		{
			if ( DmxAttr::UsesFloats( t ) )
				a->floats[ i * nComp + k ] = (float)v.v[k];
			else
				a->ints[ i * nComp + k ] = (int)v.v[k];
		}
	}
	else
	{
		error = "'" + a->name + "' needs a value of type " + DmxAttr::TypeName( t );
		return false;
	}
	return true;
}

// Elements come with the attributes scripts expect to find on them
DmxElement *ScriptHost::New( const std::string &type, const std::string &name )
{
	DmxElement *e = s.doc.Create( type.c_str(), name );
	const float zero[4] = { 0, 0, 0, 1 };
	if ( type == "DmeControlGroup" )
	{
		DmxElement *g = CreateControlGroup( s.doc, name );
		e->attrs = g->attrs;
	}
	else if ( type == "DmeDag" || type == "DmeRigHandle" || type == "DmeProjectedLight" || type == "DmeCamera" || type == "DmeGameModel" )
	{
		e->SetElem( "transform", CreateTransform( s.doc, name, Transform() ) );
		e->SetElem( "shape", NULL );
		e->SetBool( "visible", true );
		e->Array( "children", DMX_ELEMENT );
	}
	else if ( type == "DmeExpressionOperator" )
	{
		e->SetFloat( "result", 0.0f );
		e->SetStr( "expr", "" );
		e->SetBool( "spewresult", false );
	}
	else if ( type == "DmeConnectionOperator" )
	{
		e->SetElem( "input", NULL );
		e->Array( "outputs", DMX_ELEMENT );
	}
	else if ( type == "DmeAttributeReference" )
	{
		e->SetElem( "element", NULL );
		e->SetStr( "attributeName", "" );
		e->SetInt( "attributeIndex", 0 );
	}
	else if ( type == "DmePackColorOperator" )
	{
		e->SetColor( "color", 0, 0, 0, 255 );
		e->SetFloat( "red", 0.0f );
		e->SetFloat( "green", 0.0f );
		e->SetFloat( "blue", 0.0f );
		e->SetFloat( "alpha", 1.0f );
	}
	else if ( type == "DmePackVector2Operator" || type == "DmePackVector3Operator" )
	{
		bool b3 = type == "DmePackVector3Operator";
		e->SetVec( "vector", b3 ? DMX_VECTOR3 : DMX_VECTOR2, zero );
		e->SetFloat( "x", 0.0f );
		e->SetFloat( "y", 0.0f );
		if ( b3 )
			e->SetFloat( "z", 0.0f );
	}
	else if ( type == "DmeRigRotationConstraintOperator" )
		e->attrs = s.AddRotationConstraint( name )->attrs;
	else if ( type == "DmeConstraintSlave" )
	{
		e->SetElem( "target", NULL );
		e->SetVec( "position", DMX_VECTOR3, zero );
		e->SetVec( "orientation", DMX_QUATERNION, zero );
	}
	else if ( type == "DmeFloatLog" || type == "DmeVector3Log" || type == "DmeQuaternionLog" || type == "DmeBoolLog" || type == "DmeIntLog" || type == "DmeColorLog" || type == "DmeVector2Log" )
	{
		int t = type == "DmeFloatLog" ? DMX_FLOAT : type == "DmeVector3Log" ? DMX_VECTOR3 : type == "DmeQuaternionLog" ? DMX_QUATERNION : type == "DmeBoolLog" ? DMX_BOOL :
			type == "DmeIntLog" ? DMX_INT : type == "DmeColorLog" ? DMX_COLOR : DMX_VECTOR2;
		DmxElement *l = s.doc.Create( ( type + "Layer" ).c_str(), name );
		l->Array( "times", DMX_TIME );
		l->Array( "values", t );
		e->Append( "layers", l );
		e->SetElem( "curveinfo", NULL );
		e->SetBool( "usedefaultvalue", false );
	}
	return e;
}

DmxElement *ScriptHost::SetOf( DmxElement *pDag )
{
	if ( set && s.TransformControlOf( set, pDag ) )
		return set;
	const std::vector<DmxElement *> &sets = Clip()->Elems( "animationSets" );
	for ( size_t i = 0; i < sets.size(); ++i )
	{
		if ( sets[i] && s.TransformControlOf( sets[i], pDag ) )
			return sets[i];
	}
	return NULL;
}

static DmxElement *GroupOf( DmxElement *g, const DmxElement *x, int nDepth )
{
	const std::vector<DmxElement *> &controls = g->Elems( "controls" ), &children = g->Elems( "children" );
	if ( std::find( controls.begin(), controls.end(), x ) != controls.end() || std::find( children.begin(), children.end(), x ) != children.end() )
		return g;
	for ( size_t i = 0; i < children.size() && nDepth < 64; ++i )
	{
		DmxElement *f = children[i] ? GroupOf( children[i], x, nDepth + 1 ) : NULL;
		if ( f )
			return f;
	}
	return NULL;
}

static void ToEuler( const Quat &q, double *a )
{
	// Degrees around x, y and z, applied in that order
	double m00 = 1 - 2.0 * ( q.y * q.y + q.z * q.z ), m10 = 2.0 * ( q.x * q.y + q.w * q.z ), m20 = 2.0 * ( q.x * q.z - q.w * q.y );
	double m21 = 2.0 * ( q.y * q.z + q.w * q.x ), m22 = 1 - 2.0 * ( q.x * q.x + q.y * q.y );
	double m01 = 2.0 * ( q.x * q.y - q.w * q.z ), m11 = 1 - 2.0 * ( q.x * q.x + q.z * q.z );
	double c = sqrt( m00 * m00 + m10 * m10 );
	a[1] = atan2( -m20, c );
	if ( c > 1e-6 )
	{
		a[0] = atan2( m21, m22 );
		a[2] = atan2( m10, m00 );
	}
	else
	{
		a[0] = 0;
		a[2] = atan2( -m01, m11 );
	}
	for ( int i = 0; i < 3; ++i )
		a[i] *= 57.29577951308232;
}

static Quat FromEuler( const double *a )
{
	Quat q[3];
	for ( int i = 0; i < 3; ++i )
	{
		double h = a[i] * 0.008726646259971648;
		q[i] = Quat( i == 0 ? (float)sin( h ) : 0, i == 1 ? (float)sin( h ) : 0, i == 2 ? (float)sin( h ) : 0, (float)cos( h ) );
	}
	return Normalized( QuatMul( q[2], QuatMul( q[1], q[0] ) ) );
}

bool ScriptHost::Run( const std::string &f, Args a, int n, sfm_value_t *r )
{
	// Attributes
	DmxElement *e = n > 0 && a[0].type == 'i' ? Elem( a[0] ) : NULL;
	if ( f == "attrtype" || f == "get" || f == "set" || f == "count" || f == "insert" || f == "remove" || f == "addattr" || f == "delattr" ||
		 f == "name" || f == "setname" || f == "type" )
	{
		if ( !e )
		{
			error = "this element doesn't exist";
			return false;
		}
		if ( f == "name" )
			return String( r, e->name ), true;
		if ( f == "type" )
			return String( r, e->type ), true;
		if ( f == "setname" )
			return e->name = Str( a[1] ), true;
		std::string k = Str( a[1] );
		DmxAttr *attr = e->Find( k.c_str() );
		if ( f == "attrtype" )
			return Int( r, attr ? attr->type : 0 ), true;
		if ( f == "count" )
			return Int( r, attr ? attr->Count() : 0 ), true;
		if ( f == "get" )
		{
			int i = n > 2 ? (int)a[2].i : 0;
			if ( !attr || i < 0 || i >= attr->Count() )
			{
				error = "'" + k + "' has no value there";
				return false;
			}
			return Get( attr, i, r ), true;
		}
		// The layout of everything that animates may have changed
		dirty = dirty || k != "groupColor";
		if ( f == "addattr" )
		{
			int t = (int)a[2].i;
			if ( t <= DMX_UNKNOWN || t > DMX_LAST )
				return false;
			s.Touch( e->Get( k.c_str(), t ) );
			return true;
		}
		if ( f == "delattr" )
		{
			for ( size_t i = 0; i < e->attrs.size(); ++i )
			{
				// Emptied, not erased: undo still points to it
				if ( e->attrs[i].name == k && e->attrs[i].type == DMX_ELEMENT )
				{
					s.Touch( &e->attrs[i] );
					e->attrs[i].elems[0] = NULL;
				}
			}
			return true;
		}
		if ( f == "set" )
		{
			int t = (int)a[2].i, i = n > 4 ? (int)a[4].i : 0;
			if ( t <= DMX_UNKNOWN || t > DMX_LAST )
				return false;
			attr = e->Get( k.c_str(), t );
			if ( i < 0 || i >= attr->Count() )
				return false;
			s.Touch( attr );
			return Put( attr, i, a[3] );
		}
		if ( f == "insert" )
		{
			int t = (int)a[2].i, i = (int)a[3].i;
			attr = attr && attr->type == t + DMX_ARRAY_OFFSET ? attr : e->Array( k.c_str(), t );
			if ( i < 0 || i > attr->Count() )
				return false;
			s.Touch( attr );
			int nComp = DmxAttr::Components( t );
			if ( t == DMX_ELEMENT )
				attr->elems.insert( attr->elems.begin() + i, (DmxElement *)NULL );
			else if ( t == DMX_STRING || t == DMX_BINARY )
				attr->strings.insert( attr->strings.begin() + i, std::string() );
			else if ( DmxAttr::UsesFloats( t ) )
				attr->floats.insert( attr->floats.begin() + i * nComp, nComp, 0.0f );
			else
				attr->ints.insert( attr->ints.begin() + i * nComp, nComp, 0 );
			return Put( attr, i, a[4] );
		}
		if ( f == "remove" )
		{
			int i = (int)a[2].i;
			if ( !attr || !attr->IsArray() || i < 0 || i >= attr->Count() )
				return false;
			s.Touch( attr );
			int nComp = DmxAttr::Components( attr->BaseType() );
			if ( attr->BaseType() == DMX_ELEMENT )
				attr->elems.erase( attr->elems.begin() + i );
			else if ( attr->BaseType() == DMX_STRING || attr->BaseType() == DMX_BINARY )
				attr->strings.erase( attr->strings.begin() + i );
			else if ( DmxAttr::UsesFloats( attr->BaseType() ) )
				attr->floats.erase( attr->floats.begin() + i * nComp, attr->floats.begin() + ( i + 1 ) * nComp );
			else
				attr->ints.erase( attr->ints.begin() + i * nComp, attr->ints.begin() + ( i + 1 ) * nComp );
			return true;
		}
	}

	// Things that need no session
	if ( f == "new" )
		return Int( r, Id( New( Str( a[0] ), Str( a[1] ) ) ) ), true;
	if ( f == "concat" )
		return Xform( r, Concat( Xform( a[0] ), Xform( a[1] ) ) ), true;
	if ( f == "inverse" )
		return Xform( r, Inverse( Xform( a[0] ) ) ), true;
	if ( f == "toeuler" && a[0].count == 4 )
	{
		nums.resize( 3 );
		ToEuler( Normalized( Quat( (float)a[0].v[0], (float)a[0].v[1], (float)a[0].v[2], (float)a[0].v[3] ) ), nums.data() );
		return Nums( r ), true;
	}
	if ( f == "fromeuler" && a[0].count == 3 )
	{
		Quat q = FromEuler( a[0].v );
		const double v[4] = { q.x, q.y, q.z, q.w };
		nums.assign( v, v + 4 );
		return Nums( r ), true;
	}
	if ( f == "random" )
		return Float( r, rand() / ( RAND_MAX + 1.0 ) ), true;
	if ( f == "clock" )
		return Float( r, (double)clock() / CLOCKS_PER_SEC ), true;
	if ( f == "time" )
		return Int( r, time ), true;
	if ( f == "fps" )
		return Float( r, (double)TIME_UNITS_PER_SECOND / s.m_bakeStep ), true;
	if ( f == "shot" )
		return Int( r, Id( Clip() ) ), true;
	if ( f == "scene" )
		return Int( r, Id( Clip()->Elem( "scene" ) ) ), true;
	if ( f == "root" )
		return Int( r, Id( s.doc.root ) ), true;
	if ( f == "movie" )
		return Int( r, Id( s.doc.root->Elem( "activeClip" ) ) ), true;
	if ( f == "animset" )
		return Int( r, Id( set ) ), true;
	if ( f == "useanimset" )
		return set = e, true;
	if ( f == "selected" )
		return Ids( r, sel ), true;
	if ( f == "parentgroup" )
	{
		const std::vector<DmxElement *> &sets = Clip()->Elems( "animationSets" );
		DmxElement *g = NULL;
		for ( size_t i = 0; i < sets.size() && !g && e; ++i )
			g = sets[i] && sets[i]->Elem( "rootControlGroup" ) ? GroupOf( sets[i]->Elem( "rootControlGroup" ), e, 0 ) : NULL;
		return Int( r, Id( g ) ), true;
	}

	Sync();
	if ( f == "finddag" || f == "dags" )
	{
		if ( !set )
		{
			error = "nothing is selected that this could work on";
			return false;
		}
		if ( f == "dags" )
			return Ids( r, s.AnimSetDags( shot, set ) ), true;
		std::string name = Str( a[0] );
		DmxElement *d = s.FindDag( shot, set, name );
		// Other animation sets as "set:bone", or by the name alone if there's nothing else
		const std::vector<DmxElement *> &sets = Clip()->Elems( "animationSets" );
		size_t colon = name.find( ':' );
		for ( size_t i = 0; i < sets.size() && !d; ++i )
		{
			if ( !sets[i] )
				continue;
			if ( colon != std::string::npos && Lower( sets[i]->name ) == Lower( name.substr( 0, colon ) ) )
				d = s.FindDag( shot, sets[i], name.substr( colon + 1 ) );
			else if ( Lower( sets[i]->name ) == Lower( name ) || ( sets[i] == set && Lower( name ) == "transform" ) )
				d = s.FindDag( shot, sets[i], "rootTransform" );
		}
		return Int( r, Id( d ) ), true;
	}
	if ( f == "world" || f == "parentworld" )
	{
		Transform t;
		if ( !( f == "world" ? s.WorldTransform( e, t ) : s.ParentTransform( e, t ) ) )
		{
			error = "this has no position";
			return false;
		}
		return Xform( r, t ), true;
	}
	if ( f == "setworld" )
		return s.SetLiveWorld( e, Xform( a[1] ), a[2].i != 0, a[3].i != 0 ), true;
	if ( f == "write" )
	{
		std::vector<DmxElement *> l = List( a[0] );
		std::vector<int> times( 1, s.m_shots[ shot ].start );
		for ( size_t i = 0; i < l.size(); ++i )
		{
			DmxElement *t = l[i]->type == "DmeTransform" ? l[i] : l[i]->Elem( "transform" );
			if ( t )
				s.WriteLocal( shot, t, times, std::vector<Transform>( 1, ReadTransform( t ) ) );
		}
		return true;
	}
	if ( f == "refpose" )
		return s.SetReferencePose( List( a[0] ) ), true;
	if ( f == "bake" )
		return s.BakeDags( shot, List( a[0] ) ), true;
	if ( f == "unconstrain" )
		return s.RemoveConstraints( shot, List( a[0] ) ), true;
	if ( f == "setdefault" )
		return s.SetDefaults( shot, List( a[0] ) ), true;
	if ( f == "handle" && e )
		return Int( r, Id( s.CreateRigHandle( shot, e, Str( a[1] ), Xform( a[2] ), a[3].i != 0, a[4].i != 0 ) ) ), true;
	if ( f == "constraint" && e && a[6].count == 3 )
		return Int( r, Id( s.AddConstraint( shot, e, (int)a[1].i, List( a[2] ), Elem( a[3] ), Elem( a[4] ), Elem( a[5] ),
			Vec3( (float)a[6].v[0], (float)a[6].v[1], (float)a[6].v[2] ), a[7].i != 0, (float)a[8].f, a[9].i != 0 ) ) ), true;
	if ( f == "reparent" )
	{
		if ( s.Reparent( shot, e, Elem( a[1] ), a[2].i != 0, a[3].i != 0 ) )
			return true;
		error = "Can't make " + ( Elem( a[1] ) ? "\"" + Elem( a[1] )->name + "\"" : std::string( "that" ) ) + " the parent of " + ( e ? "\"" + e->name + "\"" : std::string( "nothing" ) );
		return false;
	}
	if ( f == "addchild" && e && Elem( a[1] ) )
	{
		DmxElement *c = Elem( a[1] ), *scene = Clip()->Elem( "scene" );
		if ( scene )
			RemoveFromTree( s, scene, c, 0 );
		s.Append( e, "children", c );
		dirty = true;
		return true;
	}
	if ( f == "control" )
	{
		DmxElement *owner = SetOf( e );
		return Int( r, Id( owner ? s.TransformControlOf( owner, e ) : NULL ) ), true;
	}
	if ( f == "parent" )
	{
		// The dag above, found through the tree
		std::vector<DmxElement *> open( 1, Clip()->Elem( "scene" ) );
		while ( !open.empty() )
		{
			DmxElement *d = open.back();
			open.pop_back();
			if ( !d )
				continue;
			const std::vector<DmxElement *> &c = d->Elems( "children" );
			if ( std::find( c.begin(), c.end(), e ) != c.end() )
				return Int( r, Id( d ) ), true;
			open.insert( open.end(), c.begin(), c.end() );
		}
		return Int( r, -1 ), true;
	}
	if ( f == "attachment" )
	{
		nums.clear();
		const ModelInfo *info = e ? s.GetModelInfo( e->Str( "modelName" ) ) : NULL;
		std::string name = Lower( Str( a[1] ) );
		for ( size_t i = 0; info && i < info->attachments.size(); ++i )
		{
			const ModelInfo::Attachment &at = info->attachments[i];
			if ( Lower( at.name ) != name || at.bone < 0 || at.bone >= (int)info->bones.size() )
				continue;
			// index, bone, where it is right now
			DmxElement *bone = NULL;
			const std::vector<DmxElement *> dags = set ? s.AnimSetDags( shot, set ) : std::vector<DmxElement *>();
			for ( size_t d = 0; d < dags.size() && !bone; ++d )
			{
				if ( Lower( dags[d]->name ) == Lower( info->bones[ at.bone ] ) )
					bone = dags[d];
			}
			Transform w;
			if ( !bone || !s.WorldTransform( bone, w ) )
				continue;
			w = Concat( w, at.local );
			const double v[9] = { (double)i + 1, (double)Id( bone ), w.pos.x, w.pos.y, w.pos.z, w.rot.x, w.rot.y, w.rot.z, w.rot.w };
			nums.assign( v, v + 9 );
			break;
		}
		return Nums( r ), true;
	}
	if ( ( f == "bodyparts" || f == "bodypartname" || f == "skins" ) && e )
	{
		const ModelInfo *info = s.GetModelInfo( e->Str( "modelName" ) );
		if ( f == "skins" )
			return Int( r, info ? info->skins : 1 ), true;
		if ( f == "bodypartname" )
			return info && a[1].i >= 0 && a[1].i < (int)info->bodyParts.size() ? ( String( r, info->bodyParts[ (size_t)a[1].i ].name ), true ) : false;
		nums.clear();
		for ( size_t i = 0; info && i < info->bodyParts.size(); ++i )
		{
			nums.push_back( info->bodyParts[i].base );
			nums.push_back( info->bodyParts[i].count );
		}
		return Nums( r ), true;
	}
	if ( f == "weightcontrol" )
	{
		const std::vector<DmxElement *> &controls = set ? set->Elems( "controls" ) : Clip()->Elems( "" );
		for ( size_t i = 0; i < controls.size(); ++i )
		{
			const DmxElement *ch = controls[i] ? controls[i]->Elem( "channel" ) : NULL;
			if ( ch && ch->Elem( "toElement" ) == e )
				return Int( r, Id( controls[i] ) ), true;
		}
		return Int( r, -1 ), true;
	}
	if ( f == "channel" && e )
	{
		// Goes to an element of its own until the script says where
		DmxElement *to = s.doc.Create( "DmElement", Str( a[1] ) );
		int t = (int)a[2].i;
		if ( t <= DMX_UNKNOWN || t > DMX_MATRIX || !Put( to->Get( "value", t ), 0, a[3] ) )
			return false;
		DmxElement *ch = s.FindOrCreateChannel( shot, to, "value", t, e->name );
		if ( ch )
			ch->name = Str( a[1] );
		dirty = true;
		return Int( r, Id( ch ) ), true;
	}
	if ( f == "setkey" && e )
	{
		// On the log itself, in its own time
		const std::vector<DmxElement *> &layers = e->Elems( "layers" );
		DmxAttr *times = !layers.empty() && layers.back() ? layers.back()->Find( "times" ) : NULL;
		DmxAttr *values = times ? layers.back()->Find( "values" ) : NULL, *curves = times ? layers.back()->Find( "curvetypes" ) : NULL;
		if ( !values || !values->IsArray() )
			return false;
		int at = (int)a[1].i, t = values->BaseType(), nComp = DmxAttr::Components( t );
		int i = (int)( std::lower_bound( times->ints.begin(), times->ints.end(), at ) - times->ints.begin() );
		s.Touch( times );
		s.Touch( values );
		if ( i >= (int)times->ints.size() || times->ints[i] != at )
		{
			times->ints.insert( times->ints.begin() + i, at );
			if ( t == DMX_ELEMENT || !nComp )
				return false;
			if ( DmxAttr::UsesFloats( t ) )
				values->floats.insert( values->floats.begin() + i * nComp, nComp, 0.0f );
			else
				values->ints.insert( values->ints.begin() + i * nComp, nComp, 0 );
			if ( curves )
			{
				s.Touch( curves );
				curves->ints.insert( curves->ints.begin() + i, 0 );
			}
		}
		return Put( values, i, a[2] );
	}
	if ( f == "rigof" )
		return Int( r, Id( e ? s.RigOf( shot, e ) : NULL ) ), true;
	if ( f == "beginrig" && e )
		return rig = s.BeginRig( shot, e, Str( a[1] ) ), Int( r, Id( rig ) ), true;
	if ( f == "detachrig" && e )
		return Bool( r, s.RemoveRig( shot, e ) ), true;
	if ( f == "addtorig" && e )
		return s.AddToRig( shot, e, Elem( a[1] ) ), true;
	if ( f == "hidegroup" && e && Elem( a[1] ) )
	{
		// The rig remembers what it hid, to show it again when it is detached
		const std::vector<DmxElement *> &lists = e->Elems( "animSetList" );
		DmxAttr *hidden = !lists.empty() && lists[0] ? lists[0]->Find( "hiddenGroups" ) : NULL;
		if ( !hidden )
			return false;
		s.Touch( hidden );
		hidden->strings.push_back( Elem( a[1] )->name );
		s.Touch( Elem( a[1] )->Get( "visible", DMX_BOOL ) );
		Elem( a[1] )->SetBool( "visible", false );
		return true;
	}
	if ( f == "endrig" )
	{
		// Groups that everything was moved out of
		DmxElement *root = set ? set->Elem( "rootControlGroup" ) : NULL;
		const std::vector<DmxElement *> groups = root ? root->Elems( "children" ) : std::vector<DmxElement *>();
		for ( size_t i = 0; i < groups.size(); ++i )
		{
			if ( groups[i] && ( groups[i]->name == "Rig" || groups[i]->name == "RigConstraints" ) && groups[i]->Elems( "children" ).empty() && groups[i]->Elems( "controls" ).empty() )
			{
				s.Touch( root->Find( "children" ) );
				Erase( root->Find( "children" )->elems, groups[i] );
			}
		}
		rig = NULL;
		return true;
	}
	if ( f == "model" )
	{
		std::string path = Str( a[0] );
		const ModelInfo *info = s.GetModelInfo( path );
		if ( !info )
		{
			error = "There is no model " + path;
			return false;
		}
		std::vector<BoneState> bones( info->bones.size() );
		for ( size_t i = 0; i < bones.size(); ++i )
		{
			bones[i].name = info->bones[i];
			bones[i].local = info->bind[i];
			bones[i].parent = info->parents[i];
		}
		DmxElement *m = s.AddModel( shot, path, bones );
		s.m_active = shot;
		return Int( r, Id( m ) ), true;
	}
	if ( f == "newanimset" && Elem( a[1] ) )
	{
		DmxElement *t = Elem( a[1] );
		static const char *attrs[] = { "gameModel", "camera", "light" };
		const std::vector<DmxElement *> &sets = Clip()->Elems( "animationSets" );
		for ( size_t i = 0; i < sets.size(); ++i )
		{
			for ( int k = 0; k < 3; ++k )
			{
				if ( sets[i] && sets[i]->Elem( attrs[k] ) == t )
					return sets[i]->name = Str( a[0] ), Int( r, Id( sets[i] ) ), true;
			}
		}
		bool bLight = t->type == "DmeProjectedLight";
		if ( bLight )
		{
			// What a script didn't set
			static const struct { const char *name; float value; } defaults[] =
			{
				{ "intensity", 1.0f }, { "horizontalFOV", 45.0f }, { "verticalFOV", 45.0f }, { "minDistance", 10.0f }, { "maxDistance", 1000.0f },
				{ "constantAttenuation", 0.0f }, { "linearAttenuation", 0.0f }, { "quadraticAttenuation", 1500.0f }, { "shadowFilterSize", 3.0f },
			};
			for ( size_t i = 0; i < sizeof( defaults ) / sizeof( defaults[0] ); ++i )
			{
				if ( !t->Find( defaults[i].name ) )
					t->SetFloat( defaults[i].name, defaults[i].value );
			}
			if ( !t->Find( "color" ) )
				t->SetColor( "color", 255, 255, 255, 255 );
			if ( t->Str( "texture" ).empty() )
				t->SetStr( "texture", "effects/flashlight001" );
		}
		DmxElement *as = s.CreateAnimSet( shot, Str( a[0] ), bLight ? "light" : t->type == "DmeCamera" ? "camera" : "dag", t );
		if ( bLight )
			s.AddLightControls( shot, as, t );
		else
			s.AddTransformControl( shot, as->Elem( "rootControlGroup" ), as, "transform", t->Elem( "transform" ) );
		dirty = true;
		return Int( r, Id( as ) ), true;
	}
	return false;
}

bool Session::RunScript( int nShot, int nTime, DmxElement *pAnimSet, const std::vector<DmxElement *> &selected, const std::string &name,
	const std::string &source, PrintFn pPrint, void *pUser )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() || m_undoDepth > 0 )
		return false;
	std::string api, script = ConvertPython2( source );
	for ( size_t i = 0; i < sizeof( s_ScriptApi ) / sizeof( s_ScriptApi[0] ); ++i )
		api += s_ScriptApi[i];

	Evaluate( nTime );
	m_active = nShot;
	ScriptHost host( *this, nShot, nTime, pAnimSet, selected );
	host.print = pPrint;
	host.user = pUser;
	sfm_script_source_t sources[2] = { { "script_api.py", api.c_str(), api.size() }, { name.c_str(), script.c_str(), script.size() } };

	BeginUndo( ( "Script " + name ).c_str() );
	bool bOk = sfm_script_run( sources, 2, ScriptHost::Call, ScriptHost::Print, &host, 120.0 ) != 0;
	bool bChanged = !m_undo.back().attrs.empty();
	EndUndo();
	Attach();
	if ( !bOk && bChanged )
	{
		Undo();
		m_redo.clear();
	}
	Evaluate( nTime );
	return bOk;
}

} // namespace sfm
