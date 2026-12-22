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
#include "../vpk.h"
#include "../vtx.h"

#include <algorithm>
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

static bool FindIn( const ControlGroup &g, const char *pszName, Control &out )
{
	for ( size_t i = 0; i < g.controls.size(); ++i )
	{
		if ( g.controls[i].name == pszName )
		{
			out = g.controls[i];
			return true;
		}
	}
	for ( size_t i = 0; i < g.children.size(); ++i )
	{
		if ( FindIn( g.children[i], pszName, out ) )
			return true;
	}
	return false;
}

static Control Find( const Session &s, int nShot, const char *pszSet, const char *pszControl )
{
	Control c = Control();
	bool bFound = false;
	std::vector<AnimSet> sets = s.AnimSets( nShot );
	for ( size_t i = 0; i < sets.size(); ++i )
		bFound = bFound || ( sets[i].name == pszSet && FindIn( sets[i].root, pszControl, c ) );
	if ( !bFound )
	{
		printf( "no control %s in %s\n", pszControl, pszSet );
		exit( 1 );
	}
	return c;
}

// light sliders run from 0 to 1, intensity goes up to 5000
static bool KeySlider( Session &s, int nShot, const char *pszSet, const char *pszControl, double flSeconds, float fl )
{
	return s.KeyControl( nShot, Find( s, nShot, pszSet, pszControl ), SecondsToTime( flSeconds ), &fl );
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
	std::vector<FlexInfo> flexes( 3 );
	flexes[0].name = "left_Smile"; flexes[0].group = "Mouth";
	flexes[1].name = "right_Smile"; flexes[1].group = "Mouth";
	flexes[2].name = "JawV"; flexes[2].group = "Mouth";
	flexes[0].restValue = flexes[1].restValue = 0;
	flexes[2].restValue = 0.5f;
	DmxElement *m = s.AddModel( 0, "models/player/heavy.mdl", bones, flexes );
	s.KeyTransform( 0, m->Elem( "transform" ), 0, MakeTransform( 0, 0, 0, 0 ) );
	s.KeyTransform( 0, m->Elem( "transform" ), SecondsToTime( 4 ), MakeTransform( 40, 0, 0, 180 ) );
	s.KeyTransform( 0, m->Elems( "bones" )[2], SecondsToTime( 1 ), MakeTransform( 0, 0, 20, -30 ) );
	s.KeyTransform( 0, m->Elems( "bones" )[2], SecondsToTime( 3 ), MakeTransform( 0, 0, 20, 30 ) );

	s.AddLight( 0, "light1" );
	KeySlider( s, 0, "light1", "intensity", 0, 0 );
	KeySlider( s, 0, "light1", "intensity", 2, 0.1f );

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
	CHECK( KeySlider( s, 0, "light1", "intensity", 1, 0.18f ) );		// shot time 3.0
	s.Evaluate( SecondsToTime( 0.75 ) );
	CHECK( Near( s.Lights()[0].intensity, 700 ) );
}

static void TestHierarchy()
{
	Transform p = MakeTransform( 10, 0, 0, 90 ), c = MakeTransform( 5, 0, 0, 0 );
	Transform w = Concat( p, c );
	CHECK( Near( w.pos.x, 10 ) && Near( w.pos.y, 5 ) );

	w = Concat( Inverse( p ), w );
	CHECK( Near( w.pos.x, 5 ) && Near( w.pos.y, 0 ) && Near( w.rot.w, 1 ) );

	Session s;
	BuildSample( s );
	DmxElement *scene = s.Shots()[0].clip->Elem( "scene" );
	const float pos[3] = { 0, 0, 1000 };
	scene->Elem( "transform" )->SetVec( "position", DMX_VECTOR3, pos );
	s.Evaluate( 0 );
	CHECK( Near( s.Camera().world.pos.z, 1100 ) && Near( s.Models()[0].world.pos.z, 1000 ) );
	CHECK( s.WorldTransform( s.Shots()[0].clip->Elem( "camera" ), w ) && Near( w.pos.z, 1100 ) );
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
	CHECK( s.Models()[0].flexes.size() == 4 && s.Models()[0].flexes[3].first == "smile" && Near( s.Models()[0].flexes[3].second, 0.25f ) );
	CHECK( Near( s.Models()[0].flexes[2].second, 0.5f ) );				// a slider nobody touched rests at its default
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
	CHECK( Near( Expr( "(1)+(2)+" ), 3 ) );		// SFM doesn't mind
	const char *bad[] = { "", "1 *", "nosuchvar", "nosuchfunc(1)", "lerp(1,2)", "(1", "1 2", "1 ? 2", ")" };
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
	CHECK( s.KeyFloat( 0, l, "shadowAtten", 0, 0 ) && s.KeyFloat( 0, l, "shadowAtten", SecondsToTime( 1 ), 100 )
		&& s.KeyFloat( 0, l, "shadowAtten", SecondsToTime( 2 ), 100 ) );
	DmxElement *log = NULL;
	for ( size_t i = 0; i < s.doc.ElementCount(); ++i )
	{
		if ( s.doc.ElementAt( i )->type == "DmeFloatLog" && s.doc.ElementAt( i )->name == "light1_shadowAtten" )
			log = s.doc.ElementAt( i );
	}
	CHECK( log != NULL );
	log->SetElem( "curveinfo", s.doc.Create( "DmeFloatCurveInfo", "" ) );
	DmxAttr *types = log->Elems( "layers" )[0]->Array( "curvetypes", DMX_INT );
	types->ints.assign( 3, ( 15 << 8 ) | 15 );	// hold
	s.Attach();
	s.Evaluate( SecondsToTime( 0.99 ) );
	CHECK( Near( s.Lights()[0].shadowAtten, 0 ) );
	types->ints.assign( 3, ( 1 << 8 ) | 1 );	// spline
	s.Evaluate( SecondsToTime( 1 ) );
	CHECK( Near( s.Lights()[0].shadowAtten, 100 ) );
	s.Evaluate( SecondsToTime( 0.5 ) );
	float fl = s.Lights()[0].shadowAtten;
	CHECK( fl > 50 && fl < 75 );
}

// Playing a session leaves the current pose in it (SFM does the same), so look at a fixed moment
static std::string Bytes( Session &s )
{
	std::string out;
	for ( size_t i = 0; i < s.Shots().size(); ++i )
		s.Evaluate( s.Shots()[i].start );
	s.doc.SaveBinary( out );
	return out;
}

static void TestEuler()
{
	for ( int i = 0; i < 2000; ++i )
	{
		Vec3 e( (float)( rand() % 358 - 179 ), (float)( rand() % 178 - 89 ), (float)( rand() % 358 - 179 ) );
		Vec3 r = QuatToEuler( EulerToQuat( e ) );
		CHECK( Near( e.x, r.x, 0.05f ) && Near( e.y, r.y, 0.05f ) && Near( e.z, r.z, 0.05f ) );
	}
	Vec3 f = QuatRotate( EulerToQuat( Vec3( 0, 0, 90 ) ), Vec3( 1, 0, 0 ) );		// yaw left
	CHECK( Near( f.x, 0 ) && Near( f.y, 1 ) );
	f = QuatRotate( EulerToQuat( Vec3( 0, 90, 0 ) ), Vec3( 1, 0, 0 ) );				// pitch down
	CHECK( Near( f.z, -1 ) );
}

static void TestAnimSets()
{
	Session s;
	BuildSample( s );
	std::vector<AnimSet> sets = s.AnimSets( 0 );
	CHECK( sets.size() == 3 && sets[0].name == "camera1" && sets[1].name == "heavy" && sets[2].name == "light1" );
	CHECK( sets[1].target && sets[1].target->type == "DmeGameModel" );
	Control smile = Find( s, 0, "heavy", "Smile" ), jaw = Find( s, 0, "heavy", "JawV" ), head = Find( s, 0, "heavy", "bip_head" );
	CHECK( smile.stereo && !smile.isTransform && !jaw.stereo && head.isTransform );
	CHECK( s.Cameras( 0 ).size() == 1 && s.Cameras( 0 )[0] == s.Shots()[0].clip->Elem( "camera" ) );

	// both sides of a stereo slider
	const float lr[2] = { 0.25f, 0.75f };
	CHECK( s.KeyControl( 0, smile, SecondsToTime( 1 ), lr ) );
	s.Evaluate( SecondsToTime( 1 ) );
	CHECK( Near( s.ControlValue( smile, 0 ), 0.25f ) && Near( s.ControlValue( smile, 1 ), 0.75f ) );
	CHECK( Near( s.Models()[0].flexes[0].second, 0.25f ) && Near( s.Models()[0].flexes[1].second, 0.75f ) );

	// second object with the same model gets its own name, and deleting it takes its animation along
	std::string before = Bytes( s );
	s.ClearUndo();
	DmxElement *m = s.AddModel( 0, "models/player/heavy.mdl", std::vector<BoneState>() );
	CHECK( m && m->name == "heavy2" );
	s.Evaluate( 0 );
	CHECK( s.Models().size() == 2 );
	CHECK( s.RemoveAnimSet( 0, s.AnimSets( 0 ).back().element ) );
	s.Evaluate( 0 );
	CHECK( s.Models().size() == 1 && s.AnimSets( 0 ).size() == 3 );
	CHECK( !s.RemoveAnimSet( 0, s.AnimSets( 0 )[0].element ) );		// the shot's camera has to stay
	CHECK( s.Undo() );
	s.Evaluate( 0 );
	CHECK( s.Models().size() == 2 );
	CHECK( s.Undo() && !s.Undo() );
	CHECK( Bytes( s ) == before );
}

static void TestMotionEditing()
{
	Session s;
	BuildSample( s );
	Control jaw = Find( s, 0, "heavy", "JawV" );
	TimeSelection sel;
	sel.falloffIn = SecondsToTime( 2 ); sel.holdIn = SecondsToTime( 3 );
	sel.holdOut = SecondsToTime( 5 ); sel.falloffOut = SecondsToTime( 6 );
	CHECK( Near( sel.Weight( SecondsToTime( 4 ) ), 1 ) && Near( sel.Weight( SecondsToTime( 2.5 ) ), 0.5f ) && sel.Weight( SecondsToTime( 1 ) ) == 0 );

	CHECK( s.ApplyPreset( 0, jaw, sel, PRESET_ONE, SecondsToTime( 4 ), 1.0f ) );
	const double t[] = { 1, 1.99, 2.5, 3, 4, 5, 5.5, 6.01, 8 };
	const float want[] = { 0.5f, 0.5f, 0.75f, 1, 1, 1, 0.75f, 0.5f, 0.5f };
	for ( int i = 0; i < 9; ++i )
	{
		s.Evaluate( SecondsToTime( t[i] ) );
		CHECK( Near( s.ControlValue( jaw ), want[i], 0.01f ) );
	}
	CHECK( s.ApplyPreset( 0, jaw, sel, PRESET_DEFAULT, SecondsToTime( 4 ), 1.0f ) );
	s.Evaluate( SecondsToTime( 4 ) );
	CHECK( Near( s.ControlValue( jaw ), 0.5f ) );

	// moving an animated object keeps its motion
	Control root = Find( s, 0, "heavy", "rootTransform" );
	sel.falloffIn = sel.holdIn = 0;
	sel.holdOut = sel.falloffOut = SecondsToTime( 10 );
	s.Evaluate( SecondsToTime( 2 ) );
	Transform x = s.ControlTransform( root );
	CHECK( Near( x.pos.x, 20 ) );
	x.pos.y = 100;
	CHECK( s.SetControl( 0, root, sel, x, SecondsToTime( 2 ) ) );
	s.Evaluate( SecondsToTime( 1 ) );
	CHECK( Near( s.ControlTransform( root ).pos.x, 10 ) && Near( s.ControlTransform( root ).pos.y, 100 ) );
	s.Evaluate( SecondsToTime( 4 ) );
	CHECK( Near( s.ControlTransform( root ).pos.x, 40 ) && Near( s.ControlTransform( root ).pos.y, 100 ) );

	// smoothing takes the edge off a step without moving the ends
	const float zero = 0, one = 1;
	Session s2;
	BuildSample( s2 );
	jaw = Find( s2, 0, "heavy", "JawV" );
	s2.KeyControl( 0, jaw, 0, &zero );
	s2.KeyControl( 0, jaw, SecondsToTime( 5 ), &zero );
	s2.KeyControl( 0, jaw, SecondsToTime( 5.01 ), &one );
	sel.falloffIn = SecondsToTime( 4 ); sel.holdIn = SecondsToTime( 4.2 );
	sel.holdOut = SecondsToTime( 5.8 ); sel.falloffOut = SecondsToTime( 6 );
	CHECK( s2.ApplyPreset( 0, jaw, sel, PRESET_SMOOTH, 0, 1.0f ) );
	s2.Evaluate( SecondsToTime( 5 ) );
	CHECK( s2.ControlValue( jaw ) > 0.3f && s2.ControlValue( jaw ) < 0.7f );
	s2.Evaluate( SecondsToTime( 4 ) );
	CHECK( Near( s2.ControlValue( jaw ), 0 ) );
	s2.Evaluate( SecondsToTime( 7 ) );
	CHECK( Near( s2.ControlValue( jaw ), 1 ) );
}

static void TestGraph()
{
	Session s;
	BuildSample( s );
	Control head = Find( s, 0, "heavy", "bip_head" );
	std::vector<Curve> curves = s.Curves( 0, head );
	CHECK( curves.size() == 6 && curves[5].name == "Rotation Z" );
	std::vector<CurveKey> keys = s.Keys( 0, curves[5] );
	CHECK( keys.size() == 2 && keys[0].time == SecondsToTime( 1 ) && Near( keys[0].value, -30, 0.01f ) && Near( keys[1].value, 30, 0.01f ) );
	CHECK( Near( s.CurveValue( 0, curves[5], SecondsToTime( 2 ) ), 0, 0.01f ) );

	int k = s.AddKey( 0, curves[5], SecondsToTime( 2 ) );
	CHECK( k == 1 && s.Keys( 0, curves[5] ).size() == 3 );
	CHECK( s.MoveKey( 0, curves[5], k, SecondsToTime( 2.5 ), 45 ) == 1 );
	s.Evaluate( SecondsToTime( 2.5 ) );
	CHECK( Near( QuatToEuler( s.ControlTransform( head ).rot ).z, 45, 0.01f ) );
	CHECK( Near( s.ControlTransform( head ).pos.z, 20 ) );							// position is a separate log
	s.MoveKey( 0, curves[5], k, SecondsToTime( 9 ), 45 );							// can't pass its neighbour
	keys = s.Keys( 0, curves[5] );
	CHECK( keys[1].time < keys[2].time && keys[1].time > keys[0].time );
	s.MoveKey( 0, curves[5], k, SecondsToTime( 2 ), 45 );
	CHECK( s.SetKeyMode( 0, curves[5], 0, CURVEMODE_STEP ) && s.SetKeyMode( 0, curves[5], 1, CURVEMODE_SPLINE ) );
	keys = s.Keys( 0, curves[5] );
	CHECK( keys[0].mode == CURVEMODE_STEP && keys[1].mode == CURVEMODE_SPLINE && keys[2].mode == CURVEMODE_LINEAR );
	s.Evaluate( SecondsToTime( 1.9 ) );
	CHECK( Near( QuatToEuler( s.ControlTransform( head ).rot ).z, -30, 0.01f ) );
	CHECK( s.RemoveKey( 0, curves[5], 1 ) && s.Keys( 0, curves[5] ).size() == 2 );
}

static void TestShots()
{
	Session s;
	BuildSample( s );
	s.ClearUndo();
	std::string before = Bytes( s );
	s.Evaluate( SecondsToTime( 6 ) );
	float x = s.Camera().world.pos.x;
	CHECK( s.SplitShot( 0, SecondsToTime( 4 ) ) );
	CHECK( s.Shots().size() == 3 && s.Shots()[1].start == SecondsToTime( 4 ) && s.Duration() == SecondsToTime( 15 ) );
	s.Evaluate( SecondsToTime( 6 ) );
	CHECK( s.ActiveShot() == 1 && Near( s.Camera().world.pos.x, x ) );				// splitting changes nothing you can see
	CHECK( s.KeyCamera( 1, SecondsToTime( 6 ), MakeTransform( -5, 0, 0, 0 ), 50 ) );
	s.Evaluate( SecondsToTime( 6 ) );
	CHECK( Near( s.Camera().world.pos.x, -5 ) && Near( s.Camera().fov, 50, 0.01f ) );
	CHECK( s.SetShotDuration( 1, SecondsToTime( 2 ) ) && s.Duration() == SecondsToTime( 11 ) && s.Shots()[2].start == SecondsToTime( 6 ) );
	CHECK( s.RemoveShot( 1 ) && s.Shots().size() == 2 && s.Duration() == SecondsToTime( 9 ) && s.Shots()[1].start == SecondsToTime( 4 ) );
	CHECK( s.Undo() && s.Undo() && s.Undo() && s.Undo() && !s.Undo() );
	CHECK( Bytes( s ) == before );
	CHECK( s.Redo() && s.Redo() && s.Redo() && s.Redo() && !s.Redo() );
	CHECK( s.Shots().size() == 2 );
}

// Whatever was done, undoing all of it has to give back exactly the same file, and redoing it the edited one
static void TestRandomEdits( int nRounds )
{
	for ( int nRound = 0; nRound < nRounds; ++nRound )
	{
		Session s;
		BuildSample( s );
		s.ClearUndo();
		std::string before = Bytes( s );
		static const char *names[] = { "Smile", "JawV", "rootTransform", "bip_head" };
		for ( int i = 0; i < 25; ++i )
		{
			Control c = Find( s, 0, "heavy", names[ rand() % 4 ] );
			int t = rand() % ( s.Shots()[0].duration + 1 );
			s.Evaluate( t );
			TimeSelection sel;
			int p[4];
			for ( int k = 0; k < 4; ++k )
				p[k] = rand() % 120000 - 10000;
			sel.falloffIn = p[0]; sel.holdIn = p[1]; sel.holdOut = p[2]; sel.falloffOut = p[3];
			float lr[2] = { rand() % 100 / 100.0f, rand() % 100 / 100.0f };
			Transform x = MakeTransform( (float)( rand() % 100 ), 0, 5, (float)( rand() % 360 ) );
			std::vector<Curve> curves = s.Curves( 0, c );
			const Curve &v = curves[ rand() % curves.size() ];
			int nKeys = (int)s.Keys( 0, v ).size();
			switch ( rand() % 9 )
			{
			case 0:	c.isTransform ? s.KeyControl( 0, c, t, x ) : s.KeyControl( 0, c, t, lr ); break;
			case 1:	c.isTransform ? s.SetControl( 0, c, sel, x, t ) : s.SetControl( 0, c, sel, lr, t ); break;
			case 2:	s.ApplyPreset( 0, c, sel, rand() % PRESET_COUNT, t, lr[0] ); break;
			case 3:	s.AddKey( 0, v, t ); break;
			case 4:	s.MoveKey( 0, v, nKeys ? rand() % nKeys : 0, t, lr[0] * 50 ); break;
			case 5:	s.RemoveKey( 0, v, nKeys ? rand() % nKeys : 0 ); break;
			case 6:	s.SetKeyMode( 0, v, nKeys ? rand() % nKeys : 0, rand() % 3 ); break;
			case 7:	rand() % 2 ? (void)s.SplitShot( 0, t ) : (void)s.AddLight( 0, "light" ); break;
			case 8:
				// a drag: many attempts, one undo step
				s.BeginUndo( "drag" );
				for ( int k = 0; k < 5; ++k )
				{
					s.RevertUndo();
					c.isTransform ? s.SetControl( 0, c, sel, x, t ) : s.SetControl( 0, c, sel, lr, t );
				}
				s.EndUndo();
				break;
			}
			s.Evaluate( t );
			std::vector<CurveKey> keys = s.Keys( 0, v );
			for ( size_t k = 1; k < keys.size(); ++k )
				CHECK( keys[k].time >= keys[k - 1].time );
		}
		std::string after = Bytes( s );
		while ( s.Undo() ) {}
		bool bUndone = true;
		std::string why;
		{
			// New empty attributes may stay behind, so compare what the original had
			DmxDocument a, b;
			std::string now = Bytes( s );
			CHECK( a.Load( before.data(), before.size() ) && b.Load( now.data(), now.size() ) );
			std::map<DmxGuid, DmxElement *> old;
			for ( size_t i = 0; i < a.ElementCount(); ++i )
				old[ a.ElementAt( i )->id ] = a.ElementAt( i );
			bUndone = a.ElementCount() == b.ElementCount();
			for ( size_t i = 0; i < b.ElementCount() && bUndone; ++i )
			{
				DmxElement *o = old[ b.ElementAt( i )->id ];
				for ( size_t k = 0; o && k < o->attrs.size(); ++k )
				{
					const DmxAttr *n = b.ElementAt( i )->Find( o->attrs[k].name.c_str() );
					bUndone = bUndone && n && SameValue( o->attrs[k], *n, why );
				}
				bUndone = bUndone && o;
			}
		}
		CHECK( bUndone );
		if ( !bUndone )
			printf( "  round %d: %s\n", nRound, why.c_str() );
		while ( s.Redo() ) {}
		CHECK( Bytes( s ) == after );
	}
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
		// and it has to survive being edited
		for ( int n = 0; n < (int)s.Shots().size(); ++n )
		{
			std::vector<AnimSet> sets = s.AnimSets( n );
			TimeSelection sel = { 0, 1000, 50000, 60000 };
			for ( size_t a = 0; a < sets.size(); ++a )
			{
				for ( size_t c = 0; c < sets[a].root.controls.size(); ++c )
				{
					s.ApplyPreset( n, sets[a].root.controls[c], sel, rand() % PRESET_COUNT, 2000, 1.0f );
					s.Curves( n, sets[a].root.controls[c] );
				}
			}
			s.AddLight( n, "l" );
		}
		if ( rand() % 2 )
			s.SplitShot( 0, 20000 );
		while ( s.Undo() ) {}
		std::string out;
		s.doc.SaveBinary( out );
		s.doc.SaveKeyValues2( out );
	}
	printf( "fuzz: %d corrupted files, %d still opened, none crashed\n", nRounds, nLoaded );
}

static void TestVpk()
{
	// Two folders of models, one file of another kind, some with bytes stored in the directory
	std::string v( "\x34\x12\xaa\x55\x01\0\0\0\0\0\0\0", 12 );
	#define FILE_ENTRY( name, inl ) v += name; v += '\0'; v += std::string( 4, 'c' ); v += (char)inl; v += '\0'; v += std::string( 10, 'x' ); v += "\xff\xff"; v += std::string( inl, 'd' )
	#define TEXT( t ) v += t; v += '\0'
	TEXT( "txt" ); TEXT( "models" ); FILE_ENTRY( "readme", 3 ); TEXT( "" ); TEXT( "" );
	TEXT( "mdl" ); TEXT( "models/player" ); FILE_ENTRY( "heavy", 0 ); FILE_ENTRY( "scout", 200 ); TEXT( "" );
	TEXT( "models" ); FILE_ENTRY( "error", 0 ); TEXT( "" ); TEXT( "modelsextra" ); FILE_ENTRY( "no", 0 ); TEXT( "" ); TEXT( "" ); TEXT( "" );
	std::vector<std::string> files;
	CHECK( ListVpk( v.data(), v.size(), "models", "mdl", files ) );
	CHECK( files.size() == 3 && files[0] == "models/player/heavy.mdl" && files[1] == "models/player/scout.mdl" && files[2] == "models/error.mdl" );
	for ( size_t n = 0; n < v.size(); ++n )
	{
		// exactly as long, so that reading past the end is noticed
		std::vector<char> cut( v.begin(), v.begin() + n );
		files.clear();
		ListVpk( cut.empty() ? NULL : &cut[0], n, "models", "mdl", files );
		CHECK( files.size() <= 3 );
	}
}

//-----------------------------------------------------------------------------
// Rigs, scripts, imports
//-----------------------------------------------------------------------------
static bool ArmInfo( const std::string &, ModelInfo &info )
{
	static const char *names[] = { "bip_pelvis", "bip_upperArm_L", "bip_lowerArm_L", "bip_hand_L", "prop" };
	static const int parents[] = { -1, 0, 1, 2, -1 };
	static const Vec3 pos[] = { Vec3( 0, 0, 40 ), Vec3( 0, 5, 10 ), Vec3( 10, 0, 1 ), Vec3( 9, 0, 0 ), Vec3( 50, 0, 0 ) };
	for ( int i = 0; i < 5; ++i )
	{
		info.bones.push_back( names[i] );
		info.parents.push_back( parents[i] );
		Transform t = MakeTransform( pos[i].x, pos[i].y, pos[i].z, i * 20.0f );
		info.bind.push_back( t );
	}
	ModelInfo::Attachment a;
	a.name = "muzzle";
	a.bone = 3;
	a.local = MakeTransform( 0, 0, 5, 0 );
	info.attachments.push_back( a );
	return true;
}

static DmxElement *AddArm( Session &s )
{
	s.SetModelInfoSource( ArmInfo );
	s.CreateNew( "rigs", "map", SecondsToTime( 4 ) );
	ModelInfo info;
	ArmInfo( "", info );
	std::vector<BoneState> bones( info.bones.size() );
	AnimClip clip;
	clip.bones = info.bones;
	for ( size_t i = 0; i < bones.size(); ++i )
	{
		bones[i].name = info.bones[i];
		bones[i].local = info.bind[i];
		bones[i].parent = info.parents[i];
	}
	DmxElement *m = s.AddModel( 0, "models/arm.mdl", bones );
	for ( int k = 0; k < 5; ++k )
	{
		clip.times.push_back( SecondsToTime( k ) );
		clip.poses.push_back( info.bind );
		clip.poses.back()[0] = MakeTransform( k * 10.0f, 0, 40, k * 30.0f );
		clip.poses.back()[1] = MakeTransform( 0, 5, 10, 20 + k * 5.0f );
	}
	CHECK( s.ImportAnimation( 0, m, 0, clip ) == 5 );
	return m;
}

static Vec3 Where( Session &s, DmxElement *pSet, const char *pszName )
{
	Transform t;
	CHECK( s.WorldTransform( s.FindDag( 0, pSet, pszName ), t ) );
	return t.pos;
}

static float Distance( const Vec3 &a, const Vec3 &b )
{
	return sqrtf( ( a.x - b.x ) * ( a.x - b.x ) + ( a.y - b.y ) * ( a.y - b.y ) + ( a.z - b.z ) * ( a.z - b.z ) );
}

static std::string s_Printed;
static void Collect( void *, const char *psz, size_t n ) { s_Printed.append( psz, n ); }

static bool Script( Session &s, DmxElement *pSet, const char *pszSource, double flTime = 1.0 )
{
	s_Printed.clear();
	return s.RunScript( 0, SecondsToTime( flTime ), pSet, std::vector<DmxElement *>(), "test.py", pszSource, Collect, NULL );
}

static const char s_ArmRig[] =
	"def Build():\n"
	"\trig = sfm.BeginRig( 'arm_rig' )\n"
	"        if rig == None: return\n"		// eight spaces and a tab are the same in Python 2
	"\tsfm.SetOperationMode( 'Pass' ); sfm.SelectAll(); sfm.SetReferencePose()\n"
	"\tpelvis, upper, lower, hand = [ sfmUtils.FindFirstDag( [ n ], True ) for n in ( 'bip_pelvis', 'bip_upperArm_L', 'bip_lowerArm_L', 'bip_hand_L' ) ]\n"
	"\troot = sfmUtils.CreateConstrainedHandle( 'rig_root', pelvis, bCreateControls=False )\n"
	"\thandle = sfmUtils.CreateConstrainedHandle( 'rig_hand', hand, bCreateControls=False )\n"
	"\telbow = sfmUtils.CreateOffsetHandle( 'rig_elbow', lower, vs.Vector( 0, 0, 20 ), bCreateControls=False )\n"
	"\tsfm.ClearSelection(); sfmUtils.SelectDagList( [ root, handle, elbow ] )\n"
	"\tsfm.GenerateSamples(); sfm.RemoveConstraints()\n"
	"\tsfmUtils.ParentMaintainWorld( elbow, root )\n"
	"\tsfmUtils.CreatePointOrientConstraint( root, pelvis )\n"
	"\tsfmUtils.BuildArmLeg( elbow, handle, upper, hand, True )\n"
	"\tgroup = animSet.GetRootControlGroup().CreateControlGroup( 'RigArm' )\n"
	"\tsfmUtils.AddDagControlsToGroup( group, root, handle, elbow )\n"
	"\trig.HideControlGroup( animSet.GetRootControlGroup().FindChildByName( 'Arms', False ) )\n"
	"\tsfm.EndRig()\n"
	"animSet = sfm.GetCurrentAnimationSet()\n"
	"Build();\n";

static void TestRig()
{
	Session s;
	DmxElement *m = AddArm( s );
	DmxElement *set = s.AnimSets( 0 ).back().element;
	const float times[] = { 0, 0.5f, 1.5f, 3.0f, 3.9f };
	Vec3 hand[5], pelvis[5];
	for ( int i = 0; i < 5; ++i )
	{
		s.Evaluate( SecondsToTime( times[i] ) );
		hand[i] = Where( s, set, "bip_hand_L" );
		pelvis[i] = Where( s, set, "bip_pelvis" );
	}
	std::string before = Bytes( s );
	CHECK( Script( s, set, s_ArmRig ) );
	if ( !s_Printed.empty() )
		printf( "%s", s_Printed.c_str() );
	CHECK( s.RigOf( 0, set ) && s.Unsupported().empty() );
	CHECK( !Script( s, set, "raise 'no'" ) && s.RigOf( 0, set ) );		// a failed script doesn't take the rig with it

	// The model moves as it did, now driven by the handles
	for ( int i = 0; i < 5; ++i )
	{
		s.Evaluate( SecondsToTime( times[i] ) );
		CHECK( Distance( Where( s, set, "bip_hand_L" ), hand[i] ) < 0.3f );
		CHECK( Distance( Where( s, set, "bip_pelvis" ), pelvis[i] ) < 0.05f );
		CHECK( Distance( Where( s, set, "rig_hand" ), hand[i] ) < 0.05f );
	}
	Control c;
	std::vector<AnimSet> sets = s.AnimSets( 0 );
	bool bHidden = false;
	for ( size_t i = 0; i < sets.back().root.children.size(); ++i )
		bHidden = bHidden || ( sets.back().root.children[i].name == "Arms" && !sets.back().root.children[i].visible );
	CHECK( bHidden );

	// Pulling the handle moves the hand; the arm keeps its length
	CHECK( FindIn( sets.back().root, "rig_hand", c ) );
	s.Evaluate( SecondsToTime( 1.5 ) );
	Vec3 shoulder = Where( s, set, "bip_upperArm_L" );
	Transform to = MakeTransform( hand[2].x + ( shoulder.x - hand[2].x ) * 0.3f, hand[2].y + ( shoulder.y - hand[2].y ) * 0.3f, hand[2].z + ( shoulder.z - hand[2].z ) * 0.3f + 2, 0 );
	CHECK( s.KeyControl( 0, c, SecondsToTime( 1.5 ), to ) );
	s.Evaluate( SecondsToTime( 1.5 ) );
	CHECK( Distance( Where( s, set, "bip_hand_L" ), to.pos ) < 0.02f );
	float flUpper = Distance( Where( s, set, "bip_upperArm_L" ), Where( s, set, "bip_lowerArm_L" ) );
	CHECK( Near( flUpper, sqrtf( 101.0f ), 0.01f ) );
	// Out of reach: stretched straight towards it
	CHECK( s.KeyControl( 0, c, SecondsToTime( 1.5 ), MakeTransform( 500, 0, 0, 0 ) ) );
	s.Evaluate( SecondsToTime( 1.5 ) );
	CHECK( Near( Distance( Where( s, set, "bip_upperArm_L" ), Where( s, set, "bip_hand_L" ) ), sqrtf( 101.0f ) + 9.0f, 0.05f ) );
	s.Undo();
	s.Undo();

	// What the engine gets to see agrees with it
	s.Evaluate( SecondsToTime( 1.5 ) );
	Transform w = s.Models()[0].world;
	for ( int i = 0; i < 4; ++i )
		w = Concat( w, s.Models()[0].bones[i].local );
	CHECK( Distance( w.pos, Where( s, set, "bip_hand_L" ) ) < 0.01f );

	// Detached, the movement stays
	CHECK( s.RemoveRig( 0, set ) && !s.RigOf( 0, set ) );
	CHECK( set->Elems( "operators" ).empty() );
	for ( int i = 0; i < 5; ++i )
	{
		s.Evaluate( SecondsToTime( times[i] ) );
		CHECK( Distance( Where( s, set, "bip_hand_L" ), hand[i] ) < 0.3f );
	}
	CHECK( !FindIn( s.AnimSets( 0 ).back().root, "rig_hand", c ) && FindIn( s.AnimSets( 0 ).back().root, "bip_hand_L", c ) );
	s.Undo();
	CHECK( s.RigOf( 0, set ) != NULL );

	// and it all survives a file
	std::string file = Bytes( s );
	Session r;
	r.SetModelInfoSource( ArmInfo );
	CHECK( r.doc.Load( file.data(), file.size() ) && r.Attach() );
	r.Evaluate( SecondsToTime( 0.5 ) );
	CHECK( Distance( Where( r, r.AnimSets( 0 ).back().element, "bip_hand_L" ), hand[1] ) < 0.3f );

	while ( s.Undo() ) {}
	(void)m;
}

static void TestScripts()
{
	Session s;
	AddArm( s );
	DmxElement *set = s.AnimSets( 0 ).back().element;
	s.ClearUndo();
	std::string before = Bytes( s );

	CHECK( Script( s, set,
		"import random, os, types\n"
		"from random import *\n"
		"print 'a', 1,\n"
		"print \"b %s\" % ( 2, ); print\n"
		"d = { 'x': 1 }\n"
		"if d.has_key( 'x' ) and 1 <> 2: print d.keys()[0], len( d.items() + d.items() )\n"
		"try:\n"
		"\traise 'old style'\n"
		"except Exception, e: print 'caught', e\n"
		"for i in xrange( 2 ):\n"
		"    print >>None, i, # comment, with 'quotes'\n"
		"print u'\xc3\xa4' + r'\\n', 10L, type( 'x' ) == types.StringType\n"
		"print( 'done' ) ; x = lambda a, b=2: a\n"
		"print x( 3 ), '%.2f' % sfm.GetPosition( 'bip_pelvis' )[2]" ) );
	CHECK( s_Printed == "a 1 b 2\n\nx 2\ncaught old style\n0 1 ??\\n 10 True\ndone\n3 40.00\n" );
	if ( s_Printed.empty() || s_nFailed )
		printf( "%s", s_Printed.c_str() );
	CHECK( Bytes( s ) == before && !s.Undo() );

	// Names of the script can't break the modules
	CHECK( Script( s, set, "class Element: pass\nclass Vector: pass\ndef FindDag( x ): return 5\nprint sfm.FindDag( 'bip_hand_L' ).GetName(), vs.Vector( 1, 2, 3 ) * 2" ) );
	CHECK( s_Printed == "bip_hand_L (2, 4, 6)\n" );

	// Errors say where, and leave nothing behind
	CHECK( !Script( s, set, "sfm.CreateRigHandle( 'h' )\nx = 1\nsfm.FindDag( 'bip_hand_L' ).nothing()" ) );
	CHECK( s_Printed.find( "line 3" ) != std::string::npos && s_Printed.find( "'nothing'" ) != std::string::npos );
	CHECK( !s.FindDag( 0, set, "h" ) );
	CHECK( !Script( s, set, "if 1\n" ) && s_Printed.find( "SyntaxError" ) != std::string::npos );
	CHECK( !Script( s, set, "open( 'x', 'w' )" ) && !Script( s, set, "import os\nos.system( 'x' )" ) && !Script( s, set, "from PySide import QtGui\nQtGui.QWidget()" ) );
	CHECK( !Script( s, set, "def f(): f()\nf()" ) && !Script( s, set, "x = [ 1 ]\nwhile 1: x = x + x" ) );

	// Constraints without a rig, and props on bones
	CHECK( Script( s, set, "sfm.ParentConstraint( 'bip_hand_L', 'prop', mo=False )" ) );
	s.Evaluate( SecondsToTime( 2.5 ) );
	CHECK( Distance( Where( s, set, "prop" ), Where( s, set, "bip_hand_L" ) ) < 0.01f );
	CHECK( s.Undo() );
	CHECK( Script( s, set, "h = sfm.CreateAttachmentHandle( 'muzzle' )\nprint h.GetParent().GetName()" ) && s_Printed == "bip_hand_L\n" );
	s.Evaluate( SecondsToTime( 2.5 ) );
	CHECK( Near( Distance( Where( s, set, "muzzle" ), Where( s, set, "bip_hand_L" ) ), 5.0f ) );
	CHECK( Script( s, set, "sfm.Parent( 'prop', 'bip_hand_L', logMode=vs.REPARENT_LOGS_MAINTAIN_WORLD )" ) );
	s.Evaluate( SecondsToTime( 2.5 ) );
	CHECK( Distance( Where( s, set, "prop" ), Vec3( 50, 0, 0 ) ) < 0.01f );
	// the model file still has that bone at the top
	CHECK( Distance( Concat( s.Models()[0].world, s.Models()[0].bones[4].local ).pos, Vec3( 50, 0, 0 ) ) < 0.01f );

	// Locks
	{
		Session l;
		DmxElement *m = AddArm( l );
		DmxElement *lset = l.AnimSets( 0 ).back().element;
		DmxElement *prop = m->Elems( "bones" )[4], *hand = m->Elems( "bones" )[3], *upper = m->Elems( "bones" )[1];
		l.ClearUndo();
		l.Evaluate( SecondsToTime( 1 ) );
		Vec3 h = Where( l, lset, "bip_hand_L" ), p = Where( l, lset, "prop" );
		CHECK( !l.LockState( 0, prop ) && l.Lock( 0, lset, prop, hand, 3 ) && l.LockState( 0, prop ) == 3 );
		l.Evaluate( SecondsToTime( 1 ) );
		CHECK( Distance( Where( l, lset, "prop" ), p ) < 0.01f );		// nothing jumps
		l.Evaluate( SecondsToTime( 3 ) );
		float d = Distance( Where( l, lset, "prop" ), Where( l, lset, "bip_hand_L" ) );
		CHECK( Near( d, Distance( h, p ), 0.01f ) && Distance( Where( l, lset, "prop" ), p ) > 5 );
		Vec3 p3 = Where( l, lset, "prop" );
		CHECK( !l.Lock( 0, lset, upper, hand, 3 ) );		// the hand hangs from it
		l.Evaluate( SecondsToTime( 3 ) );
		CHECK( l.Unlock( 0, prop, 2 ) && l.LockState( 0, prop ) == 1 );
		l.Evaluate( SecondsToTime( 3 ) );
		CHECK( Distance( Where( l, lset, "prop" ), p3 ) < 0.01f );
		CHECK( l.Unlock( 0, prop, 3 ) && !l.LockState( 0, prop ) && !l.Unlock( 0, prop, 3 ) );
		l.Evaluate( SecondsToTime( 3 ) );
		CHECK( Distance( Where( l, lset, "prop" ), p3 ) < 0.05f );
		while ( l.Undo() ) {}
		l.Evaluate( SecondsToTime( 3 ) );
		CHECK( Distance( Where( l, lset, "prop" ), Vec3( 50, 0, 0 ) ) < 0.01f );
		// to the world
		l.Evaluate( SecondsToTime( 1 ) );
		CHECK( l.Lock( 0, lset, hand, NULL, 1 ) );
		l.Evaluate( SecondsToTime( 3 ) );
		CHECK( Distance( Where( l, lset, "bip_hand_L" ), h ) < 0.01f );
	}

	// A light made by a script, on a bone
	CHECK( Script( s, set,
		"l = vs.CreateElement( 'DmeProjectedLight', 'lamp', 0 )\n"
		"l.color = vs.Color( 255, 0, 0, 255 )\n"
		"sfm.FindDag( 'bip_hand_L' ).AddChild( l )\n"
		"a = sfm.CreateAnimationSet( 'lamp', target=l )\n"
		"print a.FindControl( 'color_red' ).channel.toElement.GetTypeString()" ) );
	CHECK( s_Printed == "DmePackColorOperator\n" );
	s.Evaluate( SecondsToTime( 2.5 ) );
	CHECK( s.Lights().size() == 1 && Distance( s.Lights()[0].world.pos, Where( s, set, "bip_hand_L" ) ) < 0.01f && s.Lights()[0].color[0] == 1.0f && s.Lights()[0].color[1] == 0.0f );
}

static void TestImport()
{
	std::string error;
	AnimClip c;
	const char smd[] =
		"version 1\r\nnodes\r\n0 \"root\" -1\r\n3 \"child bone\" 0\r\nend\r\nskeleton\r\ntime 5\r\n0 1 2 3 0 0 0\r\n3 0 0 1 0 0 1.570796\r\n"
		"time 8\r\n0 4 2 3 0 0 0\r\nend\r\n";
	CHECK( c.LoadSmd( smd, sizeof( smd ) - 1, 30, error ) );
	CHECK( c.bones.size() == 2 && c.bones[1] == "child bone" && c.times.size() == 2 && c.Duration() == 1000 );
	CHECK( Near( c.poses[0][0].pos.x, -2 ) && Near( c.poses[0][0].pos.y, 1 ) && Near( c.poses[1][0].pos.y, 4 ) );
	CHECK( Near( c.poses[1][1].rot.z, 0.70711f ) );
	for ( size_t n = 0; n < sizeof( smd ); n += 3 )
		c.LoadSmd( smd, n, 30, error );
	CHECK( !c.LoadSmd( "hello", 5, 30, error ) && !error.empty() );

	// Out of one session into another
	Session a, b;
	AddArm( a );
	std::string file = Bytes( a );
	CHECK( c.LoadDmx( file.data(), file.size(), error ) );
	CHECK( std::find( c.bones.begin(), c.bones.end(), "bip_hand_L" ) != c.bones.end() && c.Duration() == SecondsToTime( 4 ) );
	DmxElement *m = AddArm( b );
	DmxElement *set = b.AnimSets( 0 ).back().element;
	CHECK( b.ImportAnimation( 0, m, SecondsToTime( 1 ), c ) == 5 );
	a.Evaluate( SecondsToTime( 2 ) );
	b.Evaluate( SecondsToTime( 3 ) );
	CHECK( Distance( Where( a, a.AnimSets( 0 ).back().element, "bip_hand_L" ), Where( b, set, "bip_hand_L" ) ) < 0.01f );
	a.Evaluate( SecondsToTime( 0.5 ) );
	b.Evaluate( SecondsToTime( 0.5 ) );		// what comes before stays, up to the last key
	CHECK( b.Undo() );
	b.Evaluate( SecondsToTime( 3 ) );
	a.Evaluate( SecondsToTime( 3 ) );
	CHECK( Distance( Where( a, a.AnimSets( 0 ).back().element, "bip_hand_L" ), Where( b, set, "bip_hand_L" ) ) < 0.01f );

	std::vector<std::string> mats( 2, "models/player/head" );
	CHECK( a.AddOverrideMaterials( 0, a.Models()[0].element, mats ) && !a.AddOverrideMaterials( 0, a.Models()[0].element, mats ) );
	CHECK( a.Models()[0].element->Elems( "materials" ).size() == 2 && a.Models()[0].element->Elems( "materials" )[1]->Str( "mtlName" ) == mats[1] );
	CHECK( a.RemoveOverrideMaterials( 0, a.Models()[0].element ) && a.Undo() && a.Models()[0].element->Elems( "materials" ).size() == 2 );
	CHECK( a.Undo() && a.Models()[0].element->Elems( "materials" ).empty() );
}

static void TestCameraControls()
{
	Session s;
	s.CreateNew( "camera", "map", SecondsToTime( 4 ) );
	static const char *names[] = { "fieldOfView", "focalDistance", "aperture", "toneMapScale", "bloomScale", "SSAOBias", "SSAOStrength", "SSAORadius", "transform" };
	std::vector<AnimSet> sets = s.AnimSets( 0 );
	CHECK( sets.size() == 1 && sets[0].root.children.size() == 1 && sets[0].root.children[0].name == "all" && sets[0].root.children[0].controls.size() == 9 );
	for ( int i = 0; i < 9; ++i )
		CHECK( sets[0].root.children[0].controls[i].name == names[i] );
	s.Evaluate( 0 );
	CHECK( Near( s.Camera().focalDistance, 72 ) && Near( s.Camera().aperture, 0.2f ) && Near( s.Camera().toneMapScale, 1 ) );
	CHECK( s.SetSliderUnits( 0, s.Camera().element, "focalDistance", 0, 300 ) );
	CHECK( s.SetSliderUnits( 0, s.Camera().element, "fieldOfView", 0, 33 ) );
	CHECK( !s.SetSliderUnits( 0, s.Camera().element, "nothing", 0, 33 ) );
	s.Evaluate( 0 );
	CHECK( Near( s.Camera().focalDistance, 300, 0.01f ) && Near( s.Camera().fov, 33, 0.01f ) );

	// The halves of a split shot share nothing
	CHECK( s.SplitShot( 0, SecondsToTime( 2 ) ) );
	CHECK( s.Shots()[1].clip->name == "shot2" && s.Shots()[0].clip->name != "shot2" );
	CHECK( s.SplitShot( 0, SecondsToTime( 1 ) ) && s.Shots()[1].clip->name == "shot3" );
	CHECK( s.Undo() );
	s.Evaluate( SecondsToTime( 3 ) );
	CHECK( Near( s.Camera().fov, 33, 0.01f ) );
	CHECK( s.SetSliderUnits( 1, s.Camera().element, "fieldOfView", SecondsToTime( 3 ), 80 ) );
	s.Evaluate( SecondsToTime( 1 ) );
	CHECK( Near( s.Camera().fov, 33, 0.01f ) );
}


//-----------------------------------------------------------------------------
// Mesh files of the newer model compiler: strip group headers 8 bytes longer
//-----------------------------------------------------------------------------
struct VtxWriter
{
	std::vector<unsigned char> d;
	size_t Int( int v ) { size_t at = d.size(); d.resize( at + 4 ); memcpy( &d[at], &v, 4 ); return at; }
	void Byte( int v ) { d.push_back( (unsigned char)v ); }
	void Set( size_t at, int v ) { memcpy( &d[at], &v, 4 ); }
	int Get( size_t at ) const { int v; memcpy( &v, &d[at], 4 ); return v; }
};

// One body part, one model, one LOD, one mesh with nGroups groups of 3 vertices, 3 indices, one strip
static std::vector<unsigned char> MakeVtx( int nGroups, int nGroupSize )
{
	VtxWriter w;
	w.Int( 7 ); w.Int( 24 ); w.Int( 0x00030035 ); w.Int( 3 ); w.Int( 1234 ); w.Int( 1 ); w.Int( 0 );
	w.Int( 1 ); size_t bpOff = w.Int( 0 );
	size_t bp = w.d.size(); w.Set( bpOff, (int)bp ); w.Int( 1 ); size_t mOff = w.Int( 0 );
	size_t m = w.d.size(); w.Set( mOff, (int)( m - bp ) ); w.Int( 1 ); size_t lOff = w.Int( 0 );
	size_t l = w.d.size(); w.Set( lOff, (int)( l - m ) ); w.Int( 1 ); size_t eOff = w.Int( 0 ); w.Int( 0 );
	size_t e = w.d.size(); w.Set( eOff, (int)( e - l ) ); w.Int( nGroups ); size_t gOff = w.Int( 0 ); w.Byte( 0 );
	size_t g0 = w.d.size(); w.Set( gOff, (int)( g0 - e ) );
	w.d.resize( g0 + nGroups * nGroupSize, 0 );
	for ( int g = 0; g < nGroups; ++g )
	{
		size_t gp = g0 + g * nGroupSize;
		size_t verts = w.d.size();
		for ( int v = 0; v < 3; ++v )
		{
			w.Byte( 1 ); w.Byte( 0 ); w.Byte( 0 ); w.Byte( 0 ); w.d.push_back( (unsigned char)( g * 10 + v ) ); w.d.push_back( 0 );
			w.Byte( 0 ); w.Byte( 0 ); w.Byte( 0 );
		}
		size_t idx = w.d.size();
		for ( int i = 0; i < 3; ++i ) { w.Byte( i ); w.Byte( 0 ); }
		size_t strip = w.d.size();
		w.Int( 3 ); w.Int( 0 ); w.Int( 3 ); w.Int( 0 ); w.Byte( 1 ); w.Byte( 0 ); w.Byte( 1 ); w.Int( 0 ); w.Int( 0 );
		w.Set( gp, 3 ); w.Set( gp + 4, (int)( verts - gp ) ); w.Set( gp + 8, 3 ); w.Set( gp + 12, (int)( idx - gp ) );
		w.Set( gp + 16, 1 ); w.Set( gp + 20, (int)( strip - gp ) ); w.d[gp + 24] = (unsigned char)( 2 + g );
		if ( nGroupSize == 33 ) { w.Set( gp + 25, 0 ); w.Set( gp + 29, 0 ); }
	}
	return w.d;
}

static void TestVtx()
{
	std::vector<unsigned char> out;
	// Old form, and new form with one group to a mesh: nothing to do
	std::vector<unsigned char> old = MakeVtx( 3, 25 );
	CHECK( !ConvertVtx( old.data(), old.size(), true, out ) );
	std::vector<unsigned char> one = MakeVtx( 1, 33 );
	CHECK( !ConvertVtx( one.data(), one.size(), true, out ) );

	std::vector<unsigned char> in = MakeVtx( 3, 33 );
	CHECK( ConvertVtx( in.data(), in.size(), true, out ) );
	CHECK( out.size() > in.size() );
	// Read back the old way: each group finds its own vertices, indices and strip
	VtxWriter r; r.d = out;
	int bp = r.Get( 32 ), m = bp + r.Get( bp + 4 ), l = m + r.Get( m + 4 ), e = l + r.Get( l + 4 );
	CHECK( r.Get( e ) == 3 );
	int g0 = e + r.Get( e + 4 );
	for ( int g = 0; g < 3; ++g )
	{
		int gp = g0 + g * 25;
		CHECK( r.Get( gp ) == 3 && r.Get( gp + 8 ) == 3 && r.Get( gp + 16 ) == 1 );
		CHECK( r.d[ gp + 24 ] == 2 + g );
		int verts = gp + r.Get( gp + 4 );
		CHECK( verts > 0 && verts + 27 <= (int)r.d.size() && r.d[ verts + 4 ] == g * 10 && r.d[ verts + 9 + 4 ] == g * 10 + 1 );
		int strip = gp + r.Get( gp + 20 );
		CHECK( strip > 0 && r.Get( strip ) == 3 && r.Get( strip + 8 ) == 3 );
		int idx = gp + r.Get( gp + 12 );
		CHECK( idx > 0 && r.d[ idx + 2 ] == 1 && r.d[ idx + 4 ] == 2 );
	}
	// Converted once is enough
	std::vector<unsigned char> again;
	CHECK( !ConvertVtx( out.data(), out.size(), true, again ) );

	// Damaged files are refused or converted, never read past their end
	srand( 77 );
	for ( int i = 0; i < 3000; ++i )
	{
		std::vector<unsigned char> bad = in;
		int n = 1 + rand() % 6;
		for ( int k = 0; k < n; ++k )
			bad[ rand() % bad.size() ] = (unsigned char)rand();
		if ( rand() % 4 == 0 )
			bad.resize( rand() % bad.size() );
		ConvertVtx( bad.data(), bad.size(), rand() % 2 != 0, out );
	}
	CHECK( !ConvertVtx( NULL, 0, true, out ) );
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

	TestVpk();
	TestVtx();
	TestValues();
	TestDeepChain();
	TestHierarchy();
	TestPlayback();
	TestOperators();
	TestExpressions();
	TestCurves();
	TestEuler();
	TestAnimSets();
	TestMotionEditing();
	TestGraph();
	TestShots();
	TestCameraControls();
	TestImport();
	TestRig();
	TestScripts();
	TestRandomEdits( 100 );
	TestFuzz( argc > 1 ? atoi( argv[1] ) : 2000 );
	printf( "%d checks, %d failed\n", s_nChecks, s_nFailed );
	return s_nFailed ? 1 : 0;
}
