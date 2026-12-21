//========= Custom Source Filmmaker ============//
//
// Purpose: Engine-free tests for the session core.
//
//   g++ -std=c++11 -g -fsanitize=address,undefined ../*.cpp sfm_tests.cpp -o sfm_tests && ./sfm_tests
//   cl /EHsc ..\dmx.cpp ..\session.cpp ..\expression.cpp sfm_tests.cpp && sfm_tests.exe
//
//   sfm_tests write <file> [text]	writes the sample session, for checking with other tools
//   sfm_tests compare <a> <b>		checks that two DMX files hold the same data
//   sfm_tests info <file>			prints a summary of a session
//
//==============================================//
#include "../session.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <map>
#include <set>

using namespace sfm;

static int s_nChecks, s_nFailed;
#define CHECK( x ) do { ++s_nChecks; if ( !( x ) ) { ++s_nFailed; printf( "FAILED %s:%d  %s\n", __FILE__, __LINE__, #x ); } } while ( 0 )

static bool Near( float a, float b, float eps = 1e-3f ) { return fabsf( a - b ) <= eps; }

static Transform MakeTransform( float x, float y, float z, float yaw )
{
	Transform t;
	t.pos = Vec3( x, y, z );
	float r = yaw * 0.01745329252f * 0.5f;
	t.rot = Quat( 0, 0, sinf( r ), cosf( r ) );
	return t;
}

// Structural comparison that follows element references instead of comparing indices
static bool SameValue( const DmxAttr &a, const DmxAttr &b, std::string &why )
{
	if ( a.type != b.type || a.ints != b.ints || a.strings != b.strings || a.floats.size() != b.floats.size() || a.elems.size() != b.elems.size() )
	{
		why = "attribute " + a.name + " differs";
		return false;
	}
	for ( size_t i = 0; i < a.floats.size(); ++i )
	{
		float d = fabsf( a.floats[i] - b.floats[i] );
		if ( d > 1e-5f + 1e-5f * fabsf( a.floats[i] ) )
		{
			why = "attribute " + a.name + " has a different number";
			return false;
		}
	}
	return true;
}

static bool Same( const DmxDocument &a, const DmxDocument &b, std::string &why, int *pCount = NULL )
{
	std::map<const DmxElement *, const DmxElement *> done;
	std::vector< std::pair<const DmxElement *, const DmxElement *> > todo( 1, std::make_pair( (const DmxElement *)a.root, (const DmxElement *)b.root ) );
	while ( !todo.empty() )
	{
		const DmxElement *x = todo.back().first, *y = todo.back().second;
		todo.pop_back();
		if ( !x || !y )
		{
			if ( x != y )
			{
				why = "null reference mismatch";
				return false;
			}
			continue;
		}
		if ( done.count( x ) )
		{
			if ( done[x] != y )
			{
				why = "shared element was split";
				return false;
			}
			continue;
		}
		done[x] = y;
		if ( x->name != y->name || x->type != y->type || !( x->id == y->id ) || x->attrs.size() != y->attrs.size() )
		{
			why = "element " + x->type + " " + x->name + " differs from " + y->type + " " + y->name;
			return false;
		}
		for ( size_t i = 0; i < x->attrs.size(); ++i )
		{
			const DmxAttr *o = y->Find( x->attrs[i].name.c_str() );
			if ( !o || !SameValue( x->attrs[i], *o, why ) )
			{
				why = x->type + " " + x->name + ": " + ( o ? why : "missing " + x->attrs[i].name );
				return false;
			}
			for ( size_t k = 0; k < x->attrs[i].elems.size(); ++k )
				todo.push_back( std::make_pair( x->attrs[i].elems[k], o->elems[k] ) );
		}
	}
	if ( pCount )
		*pCount = (int)done.size();
	return true;
}

static void BuildSample( Session &s )
{
	s.CreateNew( "sample", "ctf_2fort", 10 * TIME_UNITS_PER_SECOND );
	s.KeyCamera( 0, 0, MakeTransform( 0, 0, 100, 0 ), 60 );
	s.KeyCamera( 0, SecondsToTime( 10 ), MakeTransform( 100, -200, 100, 90 ), 40 );

	std::vector<BoneState> bones( 3 );
	bones[0].name = "bip_pelvis";
	bones[1].name = "bip_spine_0";
	bones[1].local = MakeTransform( 0, 0, 10, 0 );
	bones[2].name = "bip_head";
	bones[2].local = MakeTransform( 0, 0, 20, 0 );
	DmxElement *m = s.AddModel( 0, "models/player/heavy.mdl", bones );
	s.KeyTransform( 0, m->Elem( "transform" ), 0, MakeTransform( 0, 0, 0, 0 ) );
	s.KeyTransform( 0, m->Elem( "transform" ), SecondsToTime( 4 ), MakeTransform( 40, 0, 0, 180 ) );
	s.KeyTransform( 0, m->Elems( "bones" )[2], SecondsToTime( 1 ), MakeTransform( 0, 0, 20, -30 ) );
	s.KeyTransform( 0, m->Elems( "bones" )[2], SecondsToTime( 3 ), MakeTransform( 0, 0, 20, 30 ) );

	DmxElement *l = s.AddLight( 0, "light1" );
	s.KeyFloat( 0, l, "intensity", 0, 0 );
	s.KeyFloat( 0, l, "intensity", SecondsToTime( 2 ), 500 );

	s.AddShot( "shot2", "ctf_2fort", 5 * TIME_UNITS_PER_SECOND );
	s.KeyCamera( 1, SecondsToTime( 12 ), MakeTransform( 7, 8, 9, 0 ), 75 );
}

static void TestValues()
{
	DmxGuid g = DmxGuid::Create(), h;
	CHECK( h.FromString( g.ToString().c_str() ) && g == h );
	CHECK( !h.FromString( "1234" ) && !h.FromString( "zz" ) );

	// one attribute of every type, single and array, with awkward strings
	DmxDocument d;
	d.root = d.Create( "DmElement", "every \"type\"\\ \n here" );
	for ( int t = 1; t <= DMX_LAST; ++t )
	{
		DmxAttr *a = d.root->Get( DmxAttr::TypeName( t ), t );
		CHECK( DmxAttr::TypeFromName( DmxAttr::TypeName( t ) ) == t );
		int nBase = a->BaseType(), nCount = a->IsArray() ? 3 : 1;
		a->ints.clear(); a->floats.clear(); a->strings.clear(); a->elems.clear();
		for ( int i = 0; i < nCount; ++i )
		{
			if ( nBase == DMX_ELEMENT )
				a->elems.push_back( i == 1 ? NULL : d.root );
			else if ( nBase == DMX_STRING )
				a->strings.push_back( "a\tb \"q\" \\ c\n" );
			else if ( nBase == DMX_BINARY )
				a->strings.push_back( std::string( "\0\x01\xff\n", 4 ) );
			else for ( int k = 0; k < DmxAttr::Components( nBase ); ++k )
			{
				if ( DmxAttr::UsesFloats( nBase ) )
					a->floats.push_back( 0.1f * ( k + 1 ) * ( i - 1.5f ) );
				else
					a->ints.push_back( nBase == DMX_BOOL ? i & 1 : ( nBase == DMX_COLOR ? 50 * k + i : -12345 * i + k ) );
			}
		}
		CHECK( a->Count() == nCount );
	}
	d.root->Get( "empty", DMX_INT + DMX_ARRAY_OFFSET );
	DmxElement *ext = d.Create( "DmElement", "" );
	ext->external = true;
	d.root->SetElem( "elsewhere", ext );

	for ( int bText = 0; bText < 2; ++bText )
	{
		std::string data, why;
		if ( bText )
			d.SaveKeyValues2( data );
		else
			d.SaveBinary( data );
		DmxDocument r;
		CHECK( r.Load( data.data(), data.size() ) );
		if ( !r.error.empty() )
			printf( "  %s\n", r.error.c_str() );
		bool bSame = Same( d, r, why );
		CHECK( bSame );
		if ( !bSame )
			printf( "  %s: %s\n", bText ? "text" : "binary", why.c_str() );
		CHECK( r.formatVersion == SFM_SESSION_VERSION && r.format == "sfm_session" );
		CHECK( r.root && r.root->Elem( "elsewhere" ) && r.root->Elem( "elsewhere" )->external );
	}
}

// A chain of elements much longer than any recursion could survive
static void TestDeepChain()
{
	DmxDocument d;
	d.root = d.Create( "DmElement", "0" );
	DmxElement *e = d.root;
	for ( int i = 0; i < 100000; ++i )
	{
		DmxElement *n = d.Create( "DmElement", "n" );
		e->SetElem( "next", n );
		e = n;
	}
	e->SetElem( "next", d.root );	// and a loop
	for ( int bText = 0; bText < 2; ++bText )
	{
		std::string data, why;
		if ( bText )
			d.SaveKeyValues2( data );
		else
			d.SaveBinary( data );
		DmxDocument r;
		int n = 0;
		CHECK( r.Load( data.data(), data.size() ) );
		CHECK( Same( d, r, why, &n ) && n == 100001 );
	}
}

static void TestPlayback()
{
	Session s;
	BuildSample( s );
	CHECK( s.doc.formatVersion == SFM_SESSION_VERSION );
	CHECK( s.Shots().size() == 2 );
	CHECK( s.Duration() == SecondsToTime( 15 ) );
	CHECK( s.ShotAt( 0 ) == 0 && s.ShotAt( SecondsToTime( 10 ) - 1 ) == 0 && s.ShotAt( SecondsToTime( 10 ) ) == 1 );
	CHECK( s.ShotAt( SecondsToTime( 15 ) ) == 1 && s.ShotAt( SecondsToTime( 15 ) + 1 ) == -1 && s.ShotAt( -1 ) == -1 );

	s.Evaluate( SecondsToTime( 5 ) );
	CHECK( s.ActiveShot() == 0 && s.Camera().valid );
	CHECK( Near( s.Camera().world.pos.x, 50 ) && Near( s.Camera().world.pos.y, -100 ) && Near( s.Camera().world.pos.z, 100 ) );
	CHECK( Near( s.Camera().fov, 50 ) );
	Vec3 f = QuatRotate( s.Camera().world.rot, Vec3( 1, 0, 0 ) );
	CHECK( Near( f.x, 0.70710678f ) && Near( f.y, 0.70710678f ) );		// half way to 90 degrees

	s.Evaluate( SecondsToTime( 1 ) );
	CHECK( s.Models().size() == 1 && s.Models()[0].bones.size() == 3 );
	CHECK( s.Models()[0].modelName == "models/player/heavy.mdl" && s.Models()[0].bones[2].name == "bip_head" );
	CHECK( Near( s.Models()[0].world.pos.x, 10 ) );
	CHECK( s.Lights().size() == 1 && Near( s.Lights()[0].intensity, 250 ) );
	s.Evaluate( SecondsToTime( 9 ) );
	CHECK( Near( s.Models()[0].world.pos.x, 40 ) );						// holds the last key
	CHECK( Near( s.Lights()[0].intensity, 500 ) );

	// going backwards must give the same answer as going forwards
	s.Evaluate( SecondsToTime( 1 ) );
	CHECK( Near( s.Lights()[0].intensity, 250 ) );

	s.Evaluate( SecondsToTime( 12 ) );
	CHECK( s.ActiveShot() == 1 && Near( s.Camera().world.pos.x, 7 ) && s.Models().empty() );
	s.Evaluate( SecondsToTime( 99 ) );
	CHECK( s.ActiveShot() == -1 && !s.Camera().valid );
	CHECK( s.Unsupported().empty() );

	// replacing a key doesn't add another one, and keys outside the shot are refused
	CHECK( s.KeyCamera( 0, 0, MakeTransform( 1, 2, 3, 0 ), 33 ) );
	s.Evaluate( 0 );
	CHECK( Near( s.Camera().world.pos.x, 1 ) && Near( s.Camera().fov, 33 ) );
	CHECK( !s.KeyCamera( 0, SecondsToTime( 12 ), MakeTransform( 1, 2, 3, 0 ), 33 ) );

	// a shot that starts late in its own time and plays at double speed
	DmxElement *tf = s.Shots()[0].clip->Elem( "timeFrame" );
	tf->SetTime( "offset", SecondsToTime( 1 ) );
	tf->SetFloat( "scale", 2.0f );
	CHECK( s.Attach() );
	s.Evaluate( SecondsToTime( 0.5 ) );									// shot time 2.0
	CHECK( Near( s.Lights()[0].intensity, 500 ) && Near( s.Models()[0].world.pos.x, 20 ) );
	CHECK( s.KeyFloat( 0, s.Lights()[0].element, "intensity", SecondsToTime( 1 ), 900 ) );	// shot time 3.0
	s.Evaluate( SecondsToTime( 0.75 ) );
	CHECK( Near( s.Lights()[0].intensity, 700 ) );
}

static void TestHierarchy()
{
	Transform p = MakeTransform( 10, 0, 0, 90 ), c = MakeTransform( 5, 0, 0, 0 );
	Transform w = Concat( p, c );
	CHECK( Near( w.pos.x, 10 ) && Near( w.pos.y, 5 ) );

	Session s;
	BuildSample( s );
	DmxElement *scene = s.Shots()[0].clip->Elem( "scene" );
	const float pos[3] = { 0, 0, 1000 };
	scene->Elem( "transform" )->SetVec( "position", DMX_VECTOR3, pos );
	s.Evaluate( 0 );
	CHECK( Near( s.Camera().world.pos.z, 1100 ) && Near( s.Models()[0].world.pos.z, 1000 ) );
	scene->SetBool( "visible", false );
	s.Evaluate( 0 );
	CHECK( !s.Models()[0].visible && !s.Lights()[0].visible );

	// a scene that contains itself must not hang or crash
	scene->Append( "children", scene );
	s.Evaluate( 0 );
}

static void TestOperators()
{
	Session s;
	BuildSample( s );
	DmxDocument &d = s.doc;
	DmxElement *shot = s.Shots()[0].clip;

	// Same wiring SFM uses for a camera's field of view slider, listed in the wrong order on purpose:
	// channel -> expression "value" -> result -> connection -> second expression -> connection -> camera
	DmxElement *cam = d.Create( "DmeCamera", "cam2" );
	cam->SetFloat( "fieldOfView", 1 );
	shot->SetElem( "camera", cam );
	DmxElement *e1 = d.Create( "DmeExpressionOperator", "fov" ), *e2 = d.Create( "DmeExpressionOperator", "plus1" );
	e1->SetFloat( "result", 0 ); e1->SetStr( "expr", "lerp(value, lo, hi)" );
	e1->SetFloat( "value", 0 ); e1->SetFloat( "lo", 10 ); e1->SetFloat( "hi", 110 );
	e2->SetFloat( "result", 0 ); e2->SetStr( "expr", "x + 1" ); e2->SetFloat( "x", 0 );
	DmxElement *ops[2];
	DmxElement *from[2] = { e1, e2 }, *to[2] = { e2, cam };
	const char *attrs[2] = { "x", "fieldOfView" };
	for ( int i = 0; i < 2; ++i )
	{
		ops[i] = d.Create( "DmeConnectionOperator", "c" );
		DmxElement *in = d.Create( "DmeAttributeReference", "" ), *out = d.Create( "DmeAttributeReference", "" );
		in->SetElem( "element", from[i] ); in->SetStr( "attributeName", "result" ); in->SetInt( "attributeIndex", 0 );
		out->SetElem( "element", to[i] ); out->SetStr( "attributeName", attrs[i] ); out->SetInt( "attributeIndex", 0 );
		ops[i]->SetElem( "input", in );
		ops[i]->Append( "outputs", out );
	}
	shot->Append( "operators", ops[1] );
	shot->Append( "operators", e2 );
	shot->Append( "operators", ops[0] );
	shot->Append( "operators", e1 );
	shot->Append( "operators", d.Create( "DmeRigIKConstraintOperator", "ik" ) );
	CHECK( s.Attach() );
	CHECK( s.KeyFloat( 0, e1, "value", 0, 0 ) && s.KeyFloat( 0, e1, "value", SecondsToTime( 10 ), 1 ) );
	s.Evaluate( SecondsToTime( 5 ) );
	CHECK( Near( s.Camera().fov, 61 ) );								// correct on the very first frame
	s.Evaluate( SecondsToTime( 2 ) );
	CHECK( Near( s.Camera().fov, 31 ) );
	CHECK( s.Unsupported().count( "DmeRigIKConstraintOperator" ) == 1 );

	// flexes
	DmxElement *model = s.Models()[0].element;
	DmxElement *flex = d.Create( "DmeGlobalFlexControllerOperator", "smile" );
	flex->SetFloat( "flexWeight", 0 );
	model->Append( "globalFlexControllers", flex );
	CHECK( s.KeyFloat( 0, flex, "flexWeight", 0, 0 ) && s.KeyFloat( 0, flex, "flexWeight", SecondsToTime( 4 ), 1 ) );
	s.Evaluate( SecondsToTime( 1 ) );
	CHECK( s.Models()[0].flexes.size() == 1 && s.Models()[0].flexes[0].first == "smile" && Near( s.Models()[0].flexes[0].second, 0.25f ) );
}

static float Expr( const char *psz, bool *pOk = NULL )
{
	static DmxElement e;
	e.SetFloat( "value", 0.25f );
	e.SetInt( "n", 3 );
	ExpressionProgram p;
	bool ok = p.Compile( psz, &e );
	if ( pOk )
		*pOk = ok;
	else
		CHECK( ok );
	return p.Run();
}

static void TestExpressions()
{
	CHECK( Near( Expr( "1 + 2 * 3" ), 7 ) );
	CHECK( Near( Expr( "(1 + 2) * 3" ), 9 ) );
	CHECK( Near( Expr( "10 - 4 - 3" ), 3 ) );
	CHECK( Near( Expr( "-value * 4 + n" ), 2 ) );
	CHECK( Near( Expr( "lerp(value, 10, 110)" ), 35 ) );
	CHECK( Near( Expr( "rescale( value, 0, 1, 100, 0 )" ), 75 ) );
	CHECK( Near( Expr( "crescale( 5, 0, 1, 100, 0 )" ), 0 ) );
	CHECK( Near( Expr( "clamp( 7, 0, 1 )" ), 1 ) );
	CHECK( Near( Expr( "value < 1 && n >= 3 ? 5 : 6" ), 5 ) );
	CHECK( Near( Expr( "value == 1 || !n ? 5 : 6" ), 6 ) );
	CHECK( Near( Expr( "1 / 0" ), 0 ) );
	CHECK( Near( Expr( "cos( dtor( 60 ) )" ), 0.5f ) );
	CHECK( Near( Expr( "min(max(1,2),n)" ), 2 ) );
	const char *bad[] = { "", "1 +", "nosuchvar", "nosuchfunc(1)", "lerp(1,2)", "(1", "1 2", "1 ? 2", ")" };
	for ( size_t i = 0; i < sizeof( bad ) / sizeof( bad[0] ); ++i )
	{
		bool ok = true;
		Expr( bad[i], &ok );
		CHECK( !ok );
	}
	bool ok = true;
	Expr( ( std::string( 100000, '(' ) + "1" + std::string( 100000, ')' ) ).c_str(), &ok );
	CHECK( !ok );
}

static void TestCurves()
{
	Session s;
	BuildSample( s );
	DmxElement *l = s.doc.root;
	s.Evaluate( 0 );
	l = s.Lights()[0].element;
	CHECK( s.KeyFloat( 0, l, "maxDistance", 0, 0 ) && s.KeyFloat( 0, l, "maxDistance", SecondsToTime( 1 ), 100 )
		&& s.KeyFloat( 0, l, "maxDistance", SecondsToTime( 2 ), 100 ) );
	DmxElement *log = NULL;
	for ( size_t i = 0; i < s.doc.ElementCount(); ++i )
	{
		if ( s.doc.ElementAt( i )->type == "DmeFloatLog" && s.doc.ElementAt( i )->name == "light1_maxDistance" )
			log = s.doc.ElementAt( i );
	}
	CHECK( log != NULL );
	log->SetElem( "curveinfo", s.doc.Create( "DmeFloatCurveInfo", "" ) );
	DmxAttr *types = log->Elems( "layers" )[0]->Array( "curvetypes", DMX_INT );
	types->ints.assign( 3, ( 15 << 8 ) | 15 );	// hold
	s.Attach();
	s.Evaluate( SecondsToTime( 0.99 ) );
	CHECK( Near( s.Lights()[0].maxDistance, 0 ) );
	types->ints.assign( 3, ( 1 << 8 ) | 1 );	// spline
	s.Evaluate( SecondsToTime( 1 ) );
	CHECK( Near( s.Lights()[0].maxDistance, 100 ) );
	s.Evaluate( SecondsToTime( 0.5 ) );
	float fl = s.Lights()[0].maxDistance;
	CHECK( fl > 50 && fl < 75 );
}

static void TestFuzz( int nRounds )
{
	Session src;
	BuildSample( src );
	std::string bin, text;
	src.doc.SaveBinary( bin );
	src.doc.SaveKeyValues2( text );
	srand( 1234 );
	int nLoaded = 0;
	for ( int i = 0; i < nRounds; ++i )
	{
		std::string d = i & 1 ? text : bin;
		int nEdits = 1 + rand() % 8;
		for ( int k = 0; k < nEdits; ++k )
			d[ 60 + rand() % ( d.size() - 60 ) ] = (char)rand();
		if ( rand() % 4 == 0 )
			d.resize( rand() % d.size() );
		Session s;
		if ( !s.doc.Load( d.data(), d.size() ) )
		{
			CHECK( !s.doc.error.empty() && s.doc.root == NULL );
			continue;
		}
		if ( !s.Attach() )
			continue;
		++nLoaded;
		for ( int t = 0; t < 4; ++t )
			s.Evaluate( SecondsToTime( t * 3.7 ) );
		std::string out;
		s.doc.SaveBinary( out );
		s.doc.SaveKeyValues2( out );
	}
	printf( "fuzz: %d corrupted files, %d still opened, none crashed\n", nRounds, nLoaded );
}

int main( int argc, char **argv )
{
	if ( argc >= 3 && !strcmp( argv[1], "write" ) )
	{
		Session s;
		BuildSample( s );
		if ( !s.doc.SaveFile( argv[2], argc > 3 ) )
		{
			printf( "%s\n", s.doc.error.c_str() );
			return 1;
		}
		return 0;
	}
	if ( argc == 4 && !strcmp( argv[1], "compare" ) )
	{
		DmxDocument a, b;
		if ( !a.LoadFile( argv[2] ) || !b.LoadFile( argv[3] ) )
		{
			printf( "can't load: %s%s\n", a.error.c_str(), b.error.c_str() );
			return 1;
		}
		std::string why;
		int n = 0;
		bool bSame = Same( a, b, why, &n );
		printf( bSame ? "same (%d elements)\n" : "different after %d elements: ", n );
		if ( !bSame )
			printf( "%s\n", why.c_str() );
		return bSame ? 0 : 1;
	}
	if ( argc == 3 && !strcmp( argv[1], "info" ) )
	{
		Session s;
		if ( !s.doc.LoadFile( argv[2] ) || !s.Attach() )
		{
			printf( "%s\n", s.doc.error.c_str() );
			return 1;
		}
		printf( "%s %d, %d elements, %.2f s, %d sounds\n", s.doc.format.c_str(), s.doc.formatVersion, (int)s.doc.ElementCount(),
			TimeToSeconds( s.Duration() ), (int)s.Sounds().size() );
		for ( size_t i = 0; i < s.Shots().size(); ++i )
		{
			const Shot &sh = s.Shots()[i];
			s.Evaluate( sh.start );
			printf( "  %s  %.2f-%.2f  map %s  %d models  %d lights\n", sh.name.c_str(), TimeToSeconds( sh.start ),
				TimeToSeconds( sh.start + sh.duration ), sh.mapName.c_str(), (int)s.Models().size(), (int)s.Lights().size() );
		}
		std::map<std::string, int>::const_iterator it;
		for ( it = s.Unsupported().begin(); it != s.Unsupported().end(); ++it )
			printf( "  not supported yet: %s x%d\n", it->first.c_str(), it->second );
		return 0;
	}

	TestValues();
	TestDeepChain();
	TestHierarchy();
	TestPlayback();
	TestOperators();
	TestExpressions();
	TestCurves();
	TestFuzz( argc > 1 ? atoi( argv[1] ) : 2000 );
	printf( "%d checks, %d failed\n", s_nChecks, s_nFailed );
	return s_nFailed ? 1 : 0;
}
