//========= Custom Source Filmmaker ============//
//
// Purpose: Parser and evaluator for DmeExpressionOperator expressions.
//          Precedence follows the table in public/movieobjects/dmeexpressionoperator.h
//
//==============================================//
#include "session.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace sfm
{

enum ExprOp
{
	OP_CONST, OP_VAR, OP_NEG, OP_NOT,
	OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD,
	OP_LT, OP_GT, OP_LE, OP_GE, OP_EQ, OP_NE, OP_AND, OP_OR, OP_COND,

	OP_FIRST_FUNC,
	FN_ABS = OP_FIRST_FUNC, FN_SQR, FN_SQRT, FN_SIN, FN_ASIN, FN_COS, FN_ACOS, FN_TAN, FN_EXP, FN_LOG,
	FN_DTOR, FN_RTOD, FN_FLOOR, FN_CEIL, FN_ROUND, FN_SIGN,
	FN_MIN, FN_MAX, FN_ATAN2, FN_POW,
	FN_RAMP, FN_CRAMP, FN_LERP, FN_CLERP, FN_ELERP, FN_CLAMP, FN_INRANGE,
	FN_RESCALE, FN_CRESCALE,
};

static const struct { const char *name; int op; int args; } s_Functions[] =
{
	{ "abs", FN_ABS, 1 }, { "sqr", FN_SQR, 1 }, { "sqrt", FN_SQRT, 1 }, { "sin", FN_SIN, 1 }, { "asin", FN_ASIN, 1 },
	{ "cos", FN_COS, 1 }, { "acos", FN_ACOS, 1 }, { "tan", FN_TAN, 1 }, { "exp", FN_EXP, 1 }, { "log", FN_LOG, 1 },
	{ "dtor", FN_DTOR, 1 }, { "rtod", FN_RTOD, 1 }, { "floor", FN_FLOOR, 1 }, { "ceil", FN_CEIL, 1 },
	{ "round", FN_ROUND, 1 }, { "sign", FN_SIGN, 1 },
	{ "min", FN_MIN, 2 }, { "max", FN_MAX, 2 }, { "atan2", FN_ATAN2, 2 }, { "pow", FN_POW, 2 },
	{ "ramp", FN_RAMP, 3 }, { "cramp", FN_CRAMP, 3 }, { "lerp", FN_LERP, 3 }, { "clerp", FN_CLERP, 3 },
	{ "elerp", FN_ELERP, 3 }, { "clamp", FN_CLAMP, 3 }, { "inrange", FN_INRANGE, 3 },
	{ "rescale", FN_RESCALE, 5 }, { "crescale", FN_CRESCALE, 5 },
};

static const struct { const char *text; int level; int op; } s_Binary[] =
{
	// longest first within a level
	{ "||", 1, OP_OR }, { "&&", 2, OP_AND }, { "==", 3, OP_EQ }, { "!=", 3, OP_NE },
	{ "<=", 4, OP_LE }, { ">=", 4, OP_GE }, { "<", 4, OP_LT }, { ">", 4, OP_GT },
	{ "+", 5, OP_ADD }, { "-", 5, OP_SUB }, { "*", 6, OP_MUL }, { "/", 6, OP_DIV }, { "%", 6, OP_MOD },
};
enum { TOP_LEVEL = 0, UNARY_LEVEL = 7, MAX_EXPR_DEPTH = 200 };

void ExpressionProgram::Skip()
{
	while ( isspace( (unsigned char)*m_p ) )
		++m_p;
}

bool ExpressionProgram::Accept( const char *psz )
{
	Skip();
	size_t n = strlen( psz );
	if ( strncmp( m_p, psz, n ) != 0 )
		return false;
	m_p += n;
	return true;
}

int ExpressionProgram::Add( const Node &n )
{
	m_nodes.push_back( n );
	return (int)m_nodes.size() - 1;
}

bool ExpressionProgram::Compile( const std::string &expr, DmxElement *pElement )
{
	m_nodes.clear();
	m_inputs.clear();
	m_element = pElement;
	m_p = expr.c_str();
	m_ok = true;
	m_root = Parse( TOP_LEVEL, 0 );
	Skip();
	m_ok = m_ok && m_root >= 0 && *m_p == '\0';
	m_p = NULL;
	return m_ok;
}

int ExpressionProgram::Parse( int nLevel, int nDepth )
{
	if ( nDepth > MAX_EXPR_DEPTH )
		m_ok = false;
	if ( !m_ok )
		return -1;

	if ( nLevel == UNARY_LEVEL )
		return ParseUnary( nDepth + 1 );

	int left = Parse( nLevel + 1, nDepth + 1 );
	if ( nLevel == TOP_LEVEL )
	{
		if ( !m_ok || !Accept( "?" ) )
			return left;
		Node n;
		n.op = OP_COND;
		n.a[0] = left;
		n.a[1] = Parse( TOP_LEVEL, nDepth + 1 );
		if ( !Accept( ":" ) )
			m_ok = false;
		n.a[2] = Parse( TOP_LEVEL, nDepth + 1 );
		return m_ok ? Add( n ) : -1;
	}

	while ( m_ok )
	{
		// SFM puts up with expressions that end in an operator, and scripts write some: "(a)+(b)+"
		Skip();
		if ( *m_p == '+' && m_p[ 1 + strspn( m_p + 1, " \t" ) ] == '\0' )
			m_p += strlen( m_p );
		int op = -1;
		for ( size_t i = 0; i < sizeof( s_Binary ) / sizeof( s_Binary[0] ) && op < 0; ++i )
		{
			if ( s_Binary[i].level == nLevel && Accept( s_Binary[i].text ) )
				op = s_Binary[i].op;
		}
		if ( op < 0 )
			break;
		Node n;
		n.op = op;
		n.a[0] = left;
		n.a[1] = Parse( nLevel + 1, nDepth + 1 );
		left = m_ok ? Add( n ) : -1;
	}
	return left;
}

int ExpressionProgram::ParseUnary( int nDepth )
{
	if ( nDepth > MAX_EXPR_DEPTH )
	{
		m_ok = false;
		return -1;
	}
	if ( Accept( "+" ) )
		return ParseUnary( nDepth + 1 );
	Node n;
	if ( Accept( "-" ) )
		n.op = OP_NEG;
	else if ( Accept( "!" ) )
		n.op = OP_NOT;
	else
		return ParsePrimary( nDepth );
	n.a[0] = ParseUnary( nDepth + 1 );
	return m_ok ? Add( n ) : -1;
}

int ExpressionProgram::ParsePrimary( int nDepth )
{
	Skip();
	Node n;
	if ( Accept( "(" ) )
	{
		int i = Parse( TOP_LEVEL, nDepth + 1 );
		if ( !Accept( ")" ) )
			m_ok = false;
		return i;
	}

	if ( isdigit( (unsigned char)*m_p ) || *m_p == '.' )
	{
		char *pEnd;
		n.op = OP_CONST;
		n.value = strtof( m_p, &pEnd );
		if ( pEnd == m_p )
		{
			m_ok = false;
			return -1;
		}
		m_p = pEnd;
		return Add( n );
	}

	const char *pStart = m_p;
	while ( isalnum( (unsigned char)*m_p ) || *m_p == '_' )
		++m_p;
	std::string id( pStart, m_p - pStart );
	if ( id.empty() )
	{
		m_ok = false;
		return -1;
	}

	Skip();
	if ( *m_p == '(' )
	{
		for ( size_t i = 0; i < sizeof( s_Functions ) / sizeof( s_Functions[0] ); ++i )
		{
			if ( id != s_Functions[i].name )
				continue;
			++m_p;
			n.op = s_Functions[i].op;
			for ( int k = 0; k < s_Functions[i].args && m_ok; ++k )
			{
				if ( k && !Accept( "," ) )
					m_ok = false;
				n.a[k] = Parse( TOP_LEVEL, nDepth + 1 );
			}
			if ( !Accept( ")" ) )
				m_ok = false;
			return m_ok ? Add( n ) : -1;
		}
		m_ok = false;
		return -1;
	}

	const DmxAttr *a = m_element ? m_element->Find( id.c_str() ) : NULL;
	if ( !a || ( a->type != DMX_FLOAT && a->type != DMX_INT && a->type != DMX_BOOL ) )
	{
		m_ok = false;
		return -1;
	}
	n.op = OP_VAR;
	n.attr = a;
	m_inputs.push_back( a );
	return Add( n );
}

static float Clamp( float x, float lo, float hi ) { return x < lo ? lo : ( x > hi ? hi : x ); }

float ExpressionProgram::Run() const
{
	return m_ok ? Eval( m_root ) : 0.0f;
}

float ExpressionProgram::Eval( int i ) const
{
	const Node &n = m_nodes[i];
	switch ( n.op )
	{
	case OP_CONST:	return n.value;
	case OP_VAR:	return n.attr->type == DMX_FLOAT ? n.attr->floats[0] : (float)n.attr->ints[0];
	case OP_COND:	return Eval( n.a[0] ) != 0.0f ? Eval( n.a[1] ) : Eval( n.a[2] );
	case OP_AND:	return Eval( n.a[0] ) != 0.0f && Eval( n.a[1] ) != 0.0f ? 1.0f : 0.0f;
	case OP_OR:		return Eval( n.a[0] ) != 0.0f || Eval( n.a[1] ) != 0.0f ? 1.0f : 0.0f;
	}

	float a = Eval( n.a[0] );
	float b = n.a[1] >= 0 ? Eval( n.a[1] ) : 0.0f;
	float c = n.a[2] >= 0 ? Eval( n.a[2] ) : 0.0f;
	switch ( n.op )
	{
	case OP_NEG:	return -a;
	case OP_NOT:	return a == 0.0f ? 1.0f : 0.0f;
	case OP_ADD:	return a + b;
	case OP_SUB:	return a - b;
	case OP_MUL:	return a * b;
	case OP_DIV:	return b != 0.0f ? a / b : 0.0f;
	case OP_MOD:	return b != 0.0f ? fmodf( a, b ) : 0.0f;
	case OP_LT:		return a < b ? 1.0f : 0.0f;
	case OP_GT:		return a > b ? 1.0f : 0.0f;
	case OP_LE:		return a <= b ? 1.0f : 0.0f;
	case OP_GE:		return a >= b ? 1.0f : 0.0f;
	case OP_EQ:		return a == b ? 1.0f : 0.0f;
	case OP_NE:		return a != b ? 1.0f : 0.0f;

	case FN_ABS:	return fabsf( a );
	case FN_SQR:	return a * a;
	case FN_SQRT:	return a > 0.0f ? sqrtf( a ) : 0.0f;
	case FN_SIN:	return sinf( a );
	case FN_ASIN:	return asinf( Clamp( a, -1, 1 ) );
	case FN_COS:	return cosf( a );
	case FN_ACOS:	return acosf( Clamp( a, -1, 1 ) );
	case FN_TAN:	return tanf( a );
	case FN_EXP:	return expf( a );
	case FN_LOG:	return a > 0.0f ? logf( a ) : 0.0f;
	case FN_DTOR:	return a * 0.01745329252f;
	case FN_RTOD:	return a * 57.2957795131f;
	case FN_FLOOR:	return floorf( a );
	case FN_CEIL:	return ceilf( a );
	case FN_ROUND:	return floorf( a + 0.5f );
	case FN_SIGN:	return a >= 0.0f ? 1.0f : -1.0f;
	case FN_MIN:	return a < b ? a : b;
	case FN_MAX:	return a > b ? a : b;
	case FN_ATAN2:	return atan2f( a, b );
	case FN_POW:	{ float r = powf( a, b ); return r == r ? r : 0.0f; }

	case FN_RAMP:	return c != b ? ( a - b ) / ( c - b ) : ( a >= c ? 1.0f : 0.0f );
	case FN_CRAMP:	return c != b ? Clamp( ( a - b ) / ( c - b ), 0, 1 ) : ( a >= c ? 1.0f : 0.0f );
	case FN_LERP:	return b + a * ( c - b );
	case FN_CLERP:	return b + Clamp( a, 0, 1 ) * ( c - b );
	case FN_ELERP:	return b + a * a * ( 3.0f - 2.0f * a ) * ( c - b );
	case FN_CLAMP:	return Clamp( a, b, c );
	case FN_INRANGE: return a >= b && a <= c ? 1.0f : 0.0f;

	case FN_RESCALE:
	case FN_CRESCALE:	// ( x, xa, xb, ya, yb )
		{
			float ya = Eval( n.a[3] ), yb = Eval( n.a[4] );
			float t = c != b ? ( a - b ) / ( c - b ) : ( a >= c ? 1.0f : 0.0f );
			if ( n.op == FN_CRESCALE )
				t = Clamp( t, 0, 1 );
			return ya + t * ( yb - ya );
		}
	}
	return 0.0f;
}

} // namespace sfm
