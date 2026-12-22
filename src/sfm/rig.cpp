//========= Custom Source Filmmaker ============//
//
// Purpose: Constraints and rigs: handles that drive bones, and the way back to plain
//          animation. Element types and attribute names are those of the original SFM.
//
//==============================================//
#include "session.h"
#include "session_internal.h"

#include <algorithm>
#include <set>

namespace sfm
{

//-----------------------------------------------------------------------------
// Math
//-----------------------------------------------------------------------------
static Vec3 Unit( const Vec3 &v, const Vec3 &fallback )
{
	float l = Length( v );
	return l > 1e-6f ? v * ( 1.0f / l ) : fallback;
}

static Vec3 AnyPerpendicular( const Vec3 &v )
{
	return Unit( fabsf( v.z ) < 0.9f ? Cross( Vec3( 0, 0, 1 ), v ) : Cross( Vec3( 0, 1, 0 ), v ), Vec3( 0, 1, 0 ) );
}

// The rotation that turns x to a direction and keeps z as close to up as possible
static Quat Basis( const Vec3 &dir, const Vec3 &up )
{
	Vec3 x = Unit( dir, Vec3( 1, 0, 0 ) );
	Vec3 y = Cross( up, x );
	y = Length( y ) > 1e-5f ? Unit( y, y ) : AnyPerpendicular( x );
	Vec3 z = Cross( x, y );
	float m[3][3] = { { x.x, y.x, z.x }, { x.y, y.y, z.y }, { x.z, y.z, z.z } };
	Quat q;
	float tr = m[0][0] + m[1][1] + m[2][2];
	if ( tr > 0.0f )
	{
		float s = sqrtf( tr + 1.0f ) * 2.0f;
		q = Quat( ( m[2][1] - m[1][2] ) / s, ( m[0][2] - m[2][0] ) / s, ( m[1][0] - m[0][1] ) / s, 0.25f * s );
	}
	else if ( m[0][0] > m[1][1] && m[0][0] > m[2][2] )
	{
		float s = sqrtf( 1.0f + m[0][0] - m[1][1] - m[2][2] ) * 2.0f;
		q = Quat( 0.25f * s, ( m[0][1] + m[1][0] ) / s, ( m[0][2] + m[2][0] ) / s, ( m[2][1] - m[1][2] ) / s );
	}
	else if ( m[1][1] > m[2][2] )
	{
		float s = sqrtf( 1.0f + m[1][1] - m[0][0] - m[2][2] ) * 2.0f;
		q = Quat( ( m[0][1] + m[1][0] ) / s, 0.25f * s, ( m[1][2] + m[2][1] ) / s, ( m[0][2] - m[2][0] ) / s );
	}
	else
	{
		float s = sqrtf( 1.0f + m[2][2] - m[0][0] - m[1][1] ) * 2.0f;
		q = Quat( ( m[0][2] + m[2][0] ) / s, ( m[1][2] + m[2][1] ) / s, 0.25f * s, ( m[1][0] - m[0][1] ) / s );
	}
	return Normalized( q );
}

// The shortest rotation between two directions
static Quat Between( const Vec3 &from, const Vec3 &to )
{
	Vec3 a = Unit( from, Vec3( 1, 0, 0 ) ), b = Unit( to, a );
	float d = Dot( a, b );
	if ( d < -0.999999f )
	{
		Vec3 p = AnyPerpendicular( a );
		return Quat( p.x, p.y, p.z, 0.0f );
	}
	Vec3 c = Cross( a, b );
	return Normalized( Quat( c.x, c.y, c.z, 1.0f + d ) );
}

static Quat ReadQuat( const DmxElement *e, const char *pszAttr )
{
	float v[4] = { 0, 0, 0, 1 };
	e->Vec( pszAttr, v, 4 );
	return Normalized( Quat( v[0], v[1], v[2], v[3] ) );
}

static Vec3 ReadVec( const DmxElement *e, const char *pszAttr, const Vec3 &fallback = Vec3() )
{
	float v[3] = { fallback.x, fallback.y, fallback.z };
	e->Vec( pszAttr, v, 3 );
	return Vec3( v[0], v[1], v[2] );
}

static void SetQuat( DmxElement *e, const char *pszAttr, const Quat &q )
{
	const float v[4] = { q.x, q.y, q.z, q.w };
	e->SetVec( pszAttr, DMX_QUATERNION, v );
}

static void SetVec3( DmxElement *e, const char *pszAttr, const Vec3 &p )
{
	const float v[3] = { p.x, p.y, p.z };
	e->SetVec( pszAttr, DMX_VECTOR3, v );
}

void WriteTransform( DmxElement *e, const Transform &t, bool bPos, bool bRot )
{
	if ( e && bPos )
		SetVec3( e, "position", t.pos );
	if ( e && bRot )
		SetQuat( e, "orientation", t.rot );
}

static DmxElement *TransformOf( const DmxElement *e )
{
	return !e || e->type == "DmeTransform" ? const_cast<DmxElement *>( e ) : e->Elem( "transform" );
}

//-----------------------------------------------------------------------------
// Where things are
//-----------------------------------------------------------------------------
const ModelInfo *Session::GetModelInfo( const std::string &modelName ) const
{
	std::map<std::string, std::pair<bool, ModelInfo> >::iterator it = m_modelInfos.find( modelName );
	if ( it == m_modelInfos.end() )
	{
		std::pair<bool, ModelInfo> &p = m_modelInfos[ modelName ];
		p.first = m_modelInfoFn && m_modelInfoFn( modelName, p.second );
		it = m_modelInfos.find( modelName );
	}
	return it->second.first ? &it->second.second : NULL;
}

void Session::IndexNodes( const DmxElement *pDag, const DmxElement *pParent, const std::set<const DmxElement *> *pBones, const DmxElement *pModel, int nDepth ) const
{
	if ( !pDag || nDepth > 256 )
		return;
	const DmxElement *t = pDag->Elem( "transform" );
	bool bBone = pBones && pBones->count( t );
	if ( pModel && !bBone )
	{
		// Something that hangs on a bone
		if ( pBones )
			m_attached[ pModel ].push_back( std::make_pair( pDag, pParent ) );
		pBones = NULL;
	}
	if ( t )
	{
		m_parents.insert( std::make_pair( t, pParent ) );		// the first one counts
		pParent = t;
	}
	const std::vector<DmxElement *> &children = pDag->Elems( "children" );
	if ( pDag->type != "DmeGameModel" )
	{
		for ( size_t i = 0; i < children.size(); ++i )
			IndexNodes( children[i], pParent, pBones, pModel, nDepth + 1 );
		return;
	}

	const std::vector<DmxElement *> &bones = pDag->Elems( "bones" );
	std::set<const DmxElement *> transforms;
	std::map<std::string, const DmxElement *> byName;
	for ( size_t i = 0; i < bones.size(); ++i )
	{
		if ( !bones[i] )
			continue;
		byName[ Lower( BoneName( bones[i]->name ) ) ] = TransformOf( bones[i] );
		transforms.insert( TransformOf( bones[i] ) );
	}
	for ( size_t i = 0; i < children.size(); ++i )
		IndexNodes( children[i], pParent, &transforms, pDag, nDepth + 1 );

	// Bones without a dag know their parents from the model file. Those with one may have been moved to another.
	const ModelInfo *info = GetModelInfo( pDag->Str( "modelName" ) );
	for ( size_t i = 0; info && i < info->bones.size(); ++i )
	{
		std::map<std::string, const DmxElement *>::iterator it = byName.find( Lower( info->bones[i] ) );
		if ( it == byName.end() || !it->second )
			continue;
		int nParent = info->parents[i];
		std::map<std::string, const DmxElement *>::iterator p = nParent >= 0 ? byName.find( Lower( info->bones[ nParent ] ) ) : byName.end();
		m_boneParents[ it->second ] = p != byName.end() ? p->second : t;
	}
	for ( std::set<const DmxElement *>::iterator it = transforms.begin(); it != transforms.end(); ++it )
	{
		if ( *it )
			m_boneParents.insert( std::make_pair( *it, t ) );
	}
}

void Session::EnsureNodes() const
{
	if ( m_active < 0 || m_parentsShot == m_active )
		return;
	m_parents.clear();
	m_boneParents.clear();
	m_attached.clear();
	m_parentsShot = m_active;
	IndexNodes( m_shots[ m_active ].clip->Elem( "scene" ), NULL, NULL, NULL, 0 );
	// Only now: a bone's dag can be anywhere in the scene
	m_parents.insert( m_boneParents.begin(), m_boneParents.end() );
}

Transform Session::NodeWorld( const DmxElement *t ) const
{
	const DmxElement *chain[ 256 ];
	int n = 0;
	while ( t && n < 256 )
	{
		chain[ n++ ] = t;
		std::map<const DmxElement *, const DmxElement *>::const_iterator it = m_parents.find( t );
		t = it != m_parents.end() ? it->second : NULL;
	}
	Transform world;
	while ( n-- > 0 )
		world = Concat( world, ReadTransform( chain[n] ) );
	return world;
}

bool Session::WorldTransform( const DmxElement *pDag, Transform &world ) const
{
	const DmxElement *t = TransformOf( pDag );
	if ( m_active < 0 || !t )
		return false;
	EnsureNodes();
	world = NodeWorld( t );
	return true;
}

bool Session::ParentTransform( const DmxElement *pDag, Transform &world ) const
{
	const DmxElement *t = TransformOf( pDag );
	if ( m_active < 0 || !t )
		return false;
	EnsureNodes();
	std::map<const DmxElement *, const DmxElement *>::const_iterator it = m_parents.find( t );
	world = it != m_parents.end() && it->second ? NodeWorld( it->second ) : Transform();
	return true;
}

//-----------------------------------------------------------------------------
// Constraints
//-----------------------------------------------------------------------------
struct Session::Constraint
{
	struct Target
	{
		const DmxElement *element, *transform;
		const DmxAttr *weight;
	};
	int			type;
	DmxElement	*op;
	DmxElement	*slave, *mid, *end;		// transforms; mid and end only for IK
	const DmxElement *pole;
	std::vector<Target> targets;
};

static const char *s_ConstraintTypes[ CONSTRAINT_COUNT ] =
{
	"DmeRigPointConstraintOperator", "DmeRigOrientConstraintOperator", "DmeRigParentConstraintOperator",
	"DmeRigAimConstraintOperator", "DmeRigIKConstraintOperator", "DmeRigRotationConstraintOperator",
};

static int ConstraintTypeOf( const DmxElement *e )
{
	for ( int i = 0; e && i < CONSTRAINT_COUNT; ++i )
	{
		if ( e->type == s_ConstraintTypes[i] )
			return i;
	}
	return -1;
}

static DmxElement *SlaveOf( const DmxElement *op )
{
	const DmxElement *s = op->Elem( "slave" );
	return s ? s->Elem( "target" ) : NULL;
}

bool Session::ReadConstraint( DmxElement *e, Operator &op )
{
	int nType = ConstraintTypeOf( e );
	if ( nType < 0 )
		return false;
	std::shared_ptr<Constraint> c( new Constraint );
	c->type = nType;
	c->op = e;
	c->slave = TransformOf( SlaveOf( e ) );
	c->mid = c->end = NULL;
	c->pole = NULL;
	const std::vector<DmxElement *> &targets = e->Elems( "targets" );
	for ( size_t i = 0; i < targets.size(); ++i )
	{
		Constraint::Target t;
		t.element = targets[i];
		t.transform = targets[i] ? TransformOf( targets[i]->Elem( "target" ) ) : NULL;
		t.weight = targets[i] ? targets[i]->Find( "targetWeight" ) : NULL;
		if ( t.transform && t.weight && t.weight->type == DMX_FLOAT )
			c->targets.push_back( t );
	}
	if ( nType == CONSTRAINT_IK )
	{
		c->slave = TransformOf( e->Elem( "startJoint" ) );
		c->mid = TransformOf( e->Elem( "midJoint" ) );
		c->end = TransformOf( e->Elem( "endJoint" ) );
		c->pole = TransformOf( e->Elem( "pvTarget" ) );
		if ( !c->mid || !c->end )
			return false;
	}
	if ( !c->slave || ( c->targets.empty() && nType != CONSTRAINT_ROTATION ) )
		return false;

	// Results
	std::set<const DmxAttr *> written;
	DmxElement *slaves[2] = { c->slave, c->mid };
	for ( int i = 0; i < 2; ++i )
	{
		if ( !slaves[i] )
			continue;
		if ( nType != CONSTRAINT_POINT )
			op.to.push_back( Resolve( slaves[i], "orientation", 0 ) );
		if ( nType == CONSTRAINT_POINT || nType == CONSTRAINT_PARENT )
			op.to.push_back( Resolve( slaves[i], "position", 0 ) );
	}
	for ( size_t i = 0; i < op.to.size(); ++i )
	{
		if ( !op.to[i].attr )
			return false;
		written.insert( op.to[i].attr );
	}

	// Everything it depends on, so that it runs after whatever moves its targets
	EnsureNodes();
	std::vector<const DmxElement *> reads;
	for ( size_t i = 0; i < c->targets.size(); ++i )
	{
		op.inputs.push_back( c->targets[i].weight );
		reads.push_back( c->targets[i].transform );
	}
	if ( c->pole )
		reads.push_back( c->pole );
	const DmxElement *up = nType == CONSTRAINT_AIM ? TransformOf( e->Elem( "upSpaceTarget" ) ) : NULL;
	if ( up )
		reads.push_back( up );
	if ( e->Find( "rotations" ) )
		op.inputs.push_back( e->Find( "rotations" ) );
	std::map<const DmxElement *, const DmxElement *>::const_iterator parent = m_parents.find( c->slave );
	if ( parent != m_parents.end() && parent->second )
		reads.push_back( parent->second );
	for ( size_t i = 0; i < reads.size(); ++i )
	{
		const DmxElement *t = reads[i];
		for ( int nDepth = 0; t && nDepth < 256; ++nDepth )
		{
			const DmxAttr *attrs[2] = { t->Find( "position" ), t->Find( "orientation" ) };
			for ( int k = 0; k < 2; ++k )
			{
				if ( attrs[k] && !written.count( attrs[k] ) )
					op.inputs.push_back( attrs[k] );
			}
			parent = m_parents.find( t );
			t = parent != m_parents.end() ? parent->second : NULL;
		}
	}
	op.constraint = c;
	return true;
}

struct IKPose { Vec3 mid, end, normal; };

// Where the middle joint of a two bone chain goes: lengths a and b, bending towards the pole
static IKPose SolveIK( const Vec3 &start, const Vec3 &target, const Vec3 &pole, float a, float b )
{
	IKPose r;
	Vec3 d = target - start;
	float flReach = Length( d );
	Vec3 dir = Unit( d, Vec3( 1, 0, 0 ) );
	flReach = std::min( std::max( flReach, fabsf( a - b ) + 1e-4f ), a + b - 1e-4f * ( a + b ) );
	Vec3 p = pole - start;
	p = p - dir * Dot( p, dir );
	p = Length( p ) > 1e-4f ? Unit( p, p ) : AnyPerpendicular( dir );
	float flCos = ( a * a + flReach * flReach - b * b ) / ( 2.0f * a * flReach );
	flCos = std::min( std::max( flCos, -1.0f ), 1.0f );
	r.mid = start + dir * ( a * flCos ) + p * ( a * sqrtf( 1.0f - flCos * flCos ) );
	r.end = start + dir * flReach;
	r.normal = Cross( dir, p );
	return r;
}

void Session::RunConstraint( const Constraint &c )
{
	EnsureNodes();
	std::map<const DmxElement *, const DmxElement *>::const_iterator it = m_parents.find( c.slave );
	Transform parent = it != m_parents.end() && it->second ? NodeWorld( it->second ) : Transform();
	Transform local = ReadTransform( c.slave );

	if ( c.type == CONSTRAINT_ROTATION )
	{
		const DmxAttr *axes = c.op->Find( "axies" ), *angles = c.op->Find( "rotations" );	// SFM spells it like that
		if ( !axes || !angles || axes->type != DMX_VECTOR3 + DMX_ARRAY_OFFSET || angles->type != DMX_FLOAT + DMX_ARRAY_OFFSET )
			return;
		Quat q;
		for ( int i = 0; i < std::min( axes->Count(), angles->Count() ); ++i )
		{
			Vec3 a = Unit( Vec3( axes->floats[ i * 3 ], axes->floats[ i * 3 + 1 ], axes->floats[ i * 3 + 2 ] ), Vec3( 1, 0, 0 ) );
			float h = angles->floats[i] * 0.00872664626f, s = sinf( h );
			q = QuatMul( q, Quat( a.x * s, a.y * s, a.z * s, cosf( h ) ) );
		}
		local.rot = Normalized( q );
		WriteTransform( c.slave, local, false, true );
		return;
	}

	float flTotal = 0.0f;
	for ( size_t i = 0; i < c.targets.size(); ++i )
		flTotal += std::max( c.targets[i].weight->floats[0], 0.0f );
	if ( flTotal <= 0.0f )
		return;
	// Below 1 in total, the rest stays with the object's own animation
	float flStrength = std::min( flTotal, 1.0f );

	Transform own = Concat( parent, local ), out = own;
	Vec3 pos;
	Quat rot;
	float flSoFar = 0.0f;
	for ( size_t i = 0; i < c.targets.size(); ++i )
	{
		float w = std::max( c.targets[i].weight->floats[0], 0.0f );
		if ( w <= 0.0f )
			continue;
		Transform t = NodeWorld( c.targets[i].transform );
		Vec3 vOffset = ReadVec( c.targets[i].element, "vecOffset" );
		Quat qOffset = ReadQuat( c.targets[i].element, "oOffset" );
		if ( c.type == CONSTRAINT_PARENT )
		{
			Transform o;
			o.pos = vOffset;
			o.rot = qOffset;
			t = Concat( t, o );
		}
		else
		{
			t.pos = t.pos + vOffset;
			t.rot = QuatMul( t.rot, qOffset );
		}
		pos = pos + t.pos * ( w / flTotal );
		flSoFar += w;
		rot = flSoFar == w ? t.rot : QuatSlerp( rot, t.rot, w / flSoFar );
	}

	if ( c.type == CONSTRAINT_IK )
	{
		Transform mid = ReadTransform( c.mid ), end = ReadTransform( c.end );
		Vec3 start = own.pos;
		float a = Length( mid.pos ), b = Length( end.pos );
		if ( a < 1e-4f || b < 1e-4f )
			return;
		Vec3 pole = c.pole ? NodeWorld( c.pole ).pos : start + ReadVec( c.op, "poleVector", Vec3( 1, 0, 0 ) );
		IKPose ik = SolveIK( start, pos, pole, a, b );

		// The offsets hold how the bones are twisted around their length, the correction makes sure they point exactly where they have to
		Quat s = QuatMul( Basis( ik.mid - start, ik.normal ), ReadQuat( c.op, "startOffset" ) );
		s = Normalized( QuatMul( Between( QuatRotate( s, mid.pos ), ik.mid - start ), s ) );
		Quat m = QuatMul( Basis( ik.end - ik.mid, ik.normal ), ReadQuat( c.op, "midOffset" ) );
		m = Normalized( QuatMul( Between( QuatRotate( m, end.pos ), ik.end - ik.mid ), m ) );
		Quat ownMid = QuatMul( own.rot, mid.rot );
		if ( flStrength < 1.0f )
		{
			s = QuatSlerp( own.rot, s, flStrength );
			m = QuatSlerp( ownMid, m, flStrength );
		}
		local.rot = Normalized( QuatMul( Conjugate( parent.rot ), s ) );
		mid.rot = Normalized( QuatMul( Conjugate( s ), m ) );
		WriteTransform( c.slave, local, false, true );
		WriteTransform( c.mid, mid, false, true );
		return;
	}

	bool bPos = c.type == CONSTRAINT_POINT || c.type == CONSTRAINT_PARENT;
	if ( bPos )
		out.pos = own.pos + ( pos - own.pos ) * flStrength;
	if ( c.type == CONSTRAINT_AIM )
	{
		const DmxElement *up = TransformOf( c.op->Elem( "upSpaceTarget" ) );
		Vec3 vUp = ReadVec( c.op, "upVector", Vec3( 0, 0, 1 ) );
		if ( up )
			vUp = QuatRotate( NodeWorld( up ).rot, vUp );
		rot = QuatMul( Basis( pos - own.pos, vUp ), ReadQuat( c.op, "aimOffset" ) );
	}
	if ( c.type != CONSTRAINT_POINT )
		out.rot = flStrength < 1.0f ? QuatSlerp( own.rot, rot, flStrength ) : rot;
	WriteTransform( c.slave, Concat( Inverse( parent ), out ), bPos, c.type != CONSTRAINT_POINT );
}

//-----------------------------------------------------------------------------
// Finding things
//-----------------------------------------------------------------------------
static void CollectDags( DmxElement *pDag, std::vector<DmxElement *> &out, int nDepth )
{
	const std::vector<DmxElement *> &children = pDag->Elems( "children" );
	for ( size_t i = 0; i < children.size() && nDepth < 256; ++i )
	{
		if ( children[i] )
		{
			out.push_back( children[i] );
			CollectDags( children[i], out, nDepth + 1 );
		}
	}
}

static DmxElement *TargetOf( const DmxElement *pAnimSet )
{
	static const char *names[] = { "gameModel", "camera", "light", "particleSystem" };
	for ( int i = 0; pAnimSet && i < 4; ++i )
	{
		if ( pAnimSet->Elem( names[i] ) )
			return pAnimSet->Elem( names[i] );
	}
	return NULL;
}

// Models from sessions without a tree of bones get one
void Session::EnsureBoneDags( int nShot, DmxElement *pModel )
{
	const std::vector<DmxElement *> bones = pModel->Elems( "bones" );
	std::vector<DmxElement *> dags;
	CollectDags( pModel, dags, 0 );
	std::map<const DmxElement *, DmxElement *> have;
	for ( size_t i = 0; i < dags.size(); ++i )
		have.insert( std::make_pair( TransformOf( dags[i] ), dags[i] ) );
	std::vector<DmxElement *> missing;
	for ( size_t i = 0; i < bones.size(); ++i )
	{
		DmxElement *t = TransformOf( bones[i] );
		if ( !t || have.count( t ) )
			continue;
		DmxElement *d = CreateDag( doc, "DmeDag", BoneName( bones[i]->name ), Transform() );
		d->SetElem( "transform", t );
		have[t] = d;
		missing.push_back( d );
	}
	if ( missing.empty() )
		return;
	EnsureNodes();
	for ( size_t i = 0; i < missing.size(); ++i )
	{
		std::map<const DmxElement *, const DmxElement *>::iterator p = m_parents.find( TransformOf( missing[i] ) );
		DmxElement *parent = p != m_parents.end() && have.count( p->second ) ? have[ p->second ] : pModel;
		Append( parent, "children", missing[i] );
	}
	Attach();
	m_active = nShot;
}

std::vector<DmxElement *> Session::AnimSetDags( int nShot, DmxElement *pAnimSet )
{
	std::vector<DmxElement *> out;
	DmxElement *target = TargetOf( pAnimSet );
	if ( target )
	{
		if ( target->type == "DmeGameModel" )
			EnsureBoneDags( nShot, target );
		out.push_back( target );
		CollectDags( target, out, 0 );
	}
	// Rig handles are wherever their rig put them; what makes them belong here is their control
	std::set<const DmxElement *> transforms;
	const std::vector<DmxElement *> &controls = pAnimSet->Elems( "controls" );
	for ( size_t i = 0; i < controls.size(); ++i )
	{
		if ( controls[i] && controls[i]->Elem( "rigDag" ) )
			transforms.insert( controls[i]->Elem( "rigDag" ) );
	}
	std::vector<DmxElement *> all;
	DmxElement *scene = m_shots[ nShot ].clip->Elem( "scene" );
	if ( scene )
		CollectDags( scene, all, 0 );
	for ( size_t i = 0; i < all.size(); ++i )
	{
		if ( transforms.count( all[i] ) && std::find( out.begin(), out.end(), all[i] ) == out.end() )
			out.push_back( all[i] );
	}
	return out;
}

DmxElement *Session::FindDag( int nShot, DmxElement *pAnimSet, const std::string &name )
{
	std::string wanted = Lower( name );
	if ( wanted == "roottransform" )
		return TargetOf( pAnimSet );
	std::vector<DmxElement *> dags = AnimSetDags( nShot, pAnimSet );
	for ( size_t i = 0; i < dags.size(); ++i )
	{
		if ( Lower( dags[i]->name ) == wanted )
			return dags[i];
	}
	return NULL;
}

DmxElement *Session::TransformControlOf( DmxElement *pAnimSet, const DmxElement *pDag ) const
{
	const DmxElement *t = TransformOf( pDag );
	const std::vector<DmxElement *> &controls = pAnimSet->Elems( "controls" );
	for ( size_t i = 0; t && i < controls.size(); ++i )
	{
		const DmxElement *c = controls[i];
		if ( !c )
			continue;
		if ( c->Elem( "rigDag" ) == pDag )
			return controls[i];
		const DmxElement *ch = c->Elem( "positionChannel" ) ? c->Elem( "positionChannel" ) : c->Elem( "orientationChannel" );
		if ( ch && ch->Elem( "toElement" ) == t )
			return controls[i];
	}
	return NULL;
}

//-----------------------------------------------------------------------------
// Live values
//-----------------------------------------------------------------------------
void Session::SetLiveWorld( DmxElement *pDag, const Transform &world, bool bPos, bool bRot )
{
	Transform parent;
	if ( ParentTransform( pDag, parent ) )
		WriteTransform( TransformOf( pDag ), Concat( Inverse( parent ), world ), bPos, bRot );
}

void Session::SetReferencePose( const std::vector<DmxElement *> &dags )
{
	EnsureNodes();
	std::vector<DmxElement *> all;
	if ( m_active >= 0 && m_shots[ m_active ].clip->Elem( "scene" ) )
		CollectDags( m_shots[ m_active ].clip->Elem( "scene" ), all, 0 );
	std::set<const DmxElement *> wanted;
	for ( size_t i = 0; i < dags.size(); ++i )
		wanted.insert( TransformOf( dags[i] ) );
	for ( size_t i = 0; i < all.size(); ++i )
	{
		const ModelInfo *info = all[i]->type == "DmeGameModel" ? GetModelInfo( all[i]->Str( "modelName" ) ) : NULL;
		if ( !info )
			continue;
		std::map<std::string, int> index;
		for ( size_t b = 0; b < info->bones.size(); ++b )
			index[ Lower( info->bones[b] ) ] = (int)b;
		const std::vector<DmxElement *> &bones = all[i]->Elems( "bones" );
		for ( size_t b = 0; b < bones.size(); ++b )
		{
			DmxElement *t = TransformOf( bones[b] );
			std::map<std::string, int>::iterator it = t ? index.find( Lower( BoneName( bones[b]->name ) ) ) : index.end();
			if ( it != index.end() && wanted.count( t ) )
				WriteTransform( t, info->bind[ it->second ] );
		}
	}
}

void Session::SaveLive( std::vector< std::pair<DmxElement *, Transform> > &live ) const
{
	EnsureNodes();
	for ( std::map<const DmxElement *, const DmxElement *>::const_iterator it = m_parents.begin(); it != m_parents.end(); ++it )
		live.push_back( std::make_pair( const_cast<DmxElement *>( it->first ), ReadTransform( it->first ) ) );
}

//-----------------------------------------------------------------------------
// Sampling and writing back
//-----------------------------------------------------------------------------
bool Session::SampleTimes( int nShot, const DmxElement *, std::vector<int> &times ) const
{
	const Shot &s = m_shots[ nShot ];
	times.assign( 1, s.start );
	bool bMoves = false;
	ClipOf( nShot, NULL );
	for ( std::map<const DmxElement *, DmxElement *>::const_iterator it = m_clips.begin(); it != m_clips.end() && !bMoves; ++it )
	{
		LogRef log;
		bMoves = GetLog( it->first, log ) && log.times->ints.size() > 1;
	}
	if ( bMoves )
	{
		for ( int t = s.start + m_bakeStep; t < s.start + s.duration - 1; t += m_bakeStep )
			times.push_back( t );
		if ( s.duration > 1 )
			times.push_back( s.start + s.duration - 1 );
	}
	return bMoves;
}

// Replaces all keys between the first and the last of the given times
void Session::ReplaceKeys( int nShot, DmxElement *pTransform, bool bRotation, const std::vector<int> &times, const std::vector<float> &values )
{
	DmxElement *ch = FindOrCreateChannel( nShot, pTransform, bRotation ? "orientation" : "position", bRotation ? DMX_QUATERNION : DMX_VECTOR3, pTransform->name );
	if ( ch && !ClipOf( nShot, ch ) )
	{
		Attach();
		m_active = nShot;
	}
	LogRef log;
	if ( times.empty() || !GetLog( ch, log ) || !ClipOf( nShot, ch ) )
		return;
	TouchLog( log );
	int nComp = bRotation ? 4 : 3;
	std::vector<int32_t> &t = log.times->ints;
	std::vector<int32_t> to( times.size() );
	for ( size_t i = 0; i < times.size(); ++i )
		to[i] = ToLogTime( nShot, ch, times[i] );
	int lo = (int)( std::lower_bound( t.begin(), t.end(), to.front() ) - t.begin() );
	int hi = (int)( std::upper_bound( t.begin(), t.end(), to.back() ) - t.begin() );
	t.erase( t.begin() + lo, t.begin() + hi );
	log.values->floats.erase( log.values->floats.begin() + lo * nComp, log.values->floats.begin() + hi * nComp );
	t.insert( t.begin() + lo, to.begin(), to.end() );
	log.values->floats.insert( log.values->floats.begin() + lo * nComp, values.begin(), values.end() );
	if ( log.curves )
	{
		log.curves->ints.erase( log.curves->ints.begin() + lo, log.curves->ints.begin() + hi );
		log.curves->ints.insert( log.curves->ints.begin() + lo, to.size(), CURVE_DEFAULT );
	}
}

// Animation over the whole shot. What never changes becomes a single key.
void Session::WriteLocal( int nShot, DmxElement *pTransform, const std::vector<int> &times, const std::vector<Transform> &locals )
{
	bool bPos = false, bRot = false;
	for ( size_t i = 1; i < locals.size(); ++i )
	{
		const Transform &a = locals[0], &b = locals[i];
		bPos = bPos || Length( a.pos - b.pos ) > 1e-4f;
		bRot = bRot || 1.0f - fabsf( a.rot.x * b.rot.x + a.rot.y * b.rot.y + a.rot.z * b.rot.z + a.rot.w * b.rot.w ) > 1e-7f;
	}
	const Shot s = m_shots[ nShot ];
	for ( int nPart = 0; nPart < 2; ++nPart )
	{
		// Clear the whole shot first
		std::vector<float> v;
		std::vector<int> t;
		size_t n = ( nPart ? bRot : bPos ) ? locals.size() : 1;
		for ( size_t i = 0; i < n; ++i )
		{
			const Transform &l = locals[i];
			if ( nPart )
			{
				const float q[4] = { l.rot.x, l.rot.y, l.rot.z, l.rot.w };
				v.insert( v.end(), q, q + 4 );
			}
			else
			{
				const float p[3] = { l.pos.x, l.pos.y, l.pos.z };
				v.insert( v.end(), p, p + 3 );
			}
			t.push_back( times[i] );
		}
		if ( n == 1 )
		{
			// Two keys at the ends push everything between them out, then the second one goes
			std::vector<float> two( v );
			two.insert( two.end(), v.begin(), v.end() );
			t.assign( 1, s.start );
			t.push_back( s.start + s.duration );
			ReplaceKeys( nShot, pTransform, nPart == 1, t, two );
			DmxElement *ch = FindOrCreateChannel( nShot, pTransform, nPart ? "orientation" : "position", nPart ? DMX_QUATERNION : DMX_VECTOR3, pTransform->name );
			LogRef log;
			if ( GetLog( ch, log ) && log.times->ints.size() > 1 )
			{
				std::vector<int32_t>::iterator it = std::lower_bound( log.times->ints.begin(), log.times->ints.end(), ToLogTime( nShot, ch, s.start + s.duration ) );
				int i = (int)( it - log.times->ints.begin() ), nComp = nPart ? 4 : 3;
				// Keys behind the end of the shot still need it
				if ( it != log.times->ints.end() && it + 1 == log.times->ints.end() )
				{
					log.times->ints.erase( it );
					log.values->floats.erase( log.values->floats.begin() + i * nComp, log.values->floats.begin() + ( i + 1 ) * nComp );
					if ( log.curves )
						log.curves->ints.erase( log.curves->ints.begin() + i );
				}
			}
		}
		else
			ReplaceKeys( nShot, pTransform, nPart == 1, t, v );
	}
}

void Session::BakeDags( int nShot, const std::vector<DmxElement *> &dags )
{
	BeginUndo( "Bake" );
	std::vector< std::pair<DmxElement *, Transform> > live;
	m_active = nShot;
	SaveLive( live );
	std::vector<int> times;
	SampleTimes( nShot, NULL, times );
	std::vector< std::vector<Transform> > locals( dags.size() );
	for ( size_t i = 0; i < times.size(); ++i )
	{
		Evaluate( times[i] );
		for ( size_t d = 0; d < dags.size(); ++d )
			locals[d].push_back( ReadTransform( TransformOf( dags[d] ) ) );
	}
	for ( size_t i = 0; i < live.size(); ++i )
		WriteTransform( live[i].first, live[i].second );
	for ( size_t d = 0; d < dags.size(); ++d )
	{
		if ( TransformOf( dags[d] ) )
			WriteLocal( nShot, TransformOf( dags[d] ), times, locals[d] );
	}
	m_active = nShot;
	EndUndo();
}

bool Session::Reparent( int nShot, DmxElement *pChild, DmxElement *pParent, bool bKeepLogs, bool bKeepWorld )
{
	DmxElement *scene = m_shots[ nShot ].clip->Elem( "scene" ), *t = TransformOf( pChild );
	if ( !pChild || !pParent || !scene || !t || pChild == pParent || t == pParent )
		return false;
	std::vector<DmxElement *> below;
	CollectDags( pChild, below, 0 );
	if ( std::find( below.begin(), below.end(), pParent ) != below.end() )
		return false;		// would be its own parent

	BeginUndo( "Parent" );
	m_active = nShot;
	Transform childNow, parentNow;
	WorldTransform( pChild, childNow );
	WorldTransform( pParent, parentNow );
	std::vector< std::pair<DmxElement *, Transform> > live;
	SaveLive( live );
	std::vector<int> times;
	std::vector<Transform> locals;
	if ( bKeepLogs )
	{
		SampleTimes( nShot, NULL, times );
		for ( size_t i = 0; i < times.size(); ++i )
		{
			Transform c, p;
			Evaluate( times[i] );
			WorldTransform( pChild, c );
			WorldTransform( pParent, p );
			locals.push_back( bKeepWorld ? Concat( Inverse( p ), c ) : ReadTransform( t ) );
		}
		for ( size_t i = 0; i < live.size(); ++i )
			WriteTransform( live[i].first, live[i].second );
	}
	RemoveFromTree( *this, scene, pChild, 0 );
	Append( pParent, "children", pChild );
	if ( bKeepWorld )
		WriteTransform( t, Concat( Inverse( parentNow ), childNow ) );
	if ( !bKeepLogs )
	{
		times.assign( 1, m_shots[ nShot ].start );
		locals.assign( 1, ReadTransform( t ) );
	}
	WriteLocal( nShot, t, times, locals );
	Attach();
	m_active = nShot;
	EndUndo();
	return true;
}

void Session::SetDefaults( int nShot, const std::vector<DmxElement *> &dags )
{
	for ( size_t i = 0; i < dags.size(); ++i )
	{
		DmxElement *t = TransformOf( dags[i] );
		for ( int nPart = 0; t && nPart < 2; ++nPart )
		{
			const char *pszAttr = nPart ? "orientation" : "position";
			DmxElement *ch = FindOrCreateChannel( nShot, t, pszAttr, nPart ? DMX_QUATERNION : DMX_VECTOR3, t->name );
			DmxAttr *pDefault = ch && ch->Elem( "log" ) ? ch->Elem( "log" )->Find( "defaultvalue" ) : NULL;
			const DmxAttr *pNow = t->Find( pszAttr );
			if ( pDefault && pNow && pDefault->type == pNow->type )
			{
				Touch( pDefault );
				pDefault->floats = pNow->floats;
			}
		}
	}
}

//-----------------------------------------------------------------------------
// Building rigs
//-----------------------------------------------------------------------------
DmxElement *Session::RigOf( int nShot, const DmxElement *pAnimSet ) const
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() )
		return NULL;
	const std::vector<DmxElement *> &rigs = m_shots[ nShot ].clip->Elems( "rigs" );
	for ( size_t i = 0; i < rigs.size(); ++i )
	{
		const std::vector<DmxElement *> *sets = rigs[i] ? &rigs[i]->Elems( "animSetList" ) : NULL;
		for ( size_t k = 0; sets && k < sets->size(); ++k )
		{
			if ( ( *sets )[k] && ( *sets )[k]->Elem( "animationSet" ) == pAnimSet )
				return rigs[i];
		}
	}
	return NULL;
}

static DmxElement *RigList( const DmxElement *pRig, const DmxElement *pAnimSet )
{
	const std::vector<DmxElement *> &sets = pRig->Elems( "animSetList" );
	for ( size_t k = 0; k < sets.size(); ++k )
	{
		if ( sets[k] && sets[k]->Elem( "animationSet" ) == pAnimSet )
			return sets[k];
	}
	return NULL;
}

DmxElement *Session::BeginRig( int nShot, DmxElement *pAnimSet, const std::string &name )
{
	if ( RigOf( nShot, pAnimSet ) )
		return NULL;
	DmxElement *rig = doc.Create( "DmeRig", name );
	DmxElement *e = doc.Create( "DmeRigAnimSetElements", "rigElements_" + pAnimSet->name );
	e->SetElem( "animationSet", pAnimSet );
	e->Array( "elementList", DMX_ELEMENT );
	e->Array( "hiddenGroups", DMX_STRING );
	rig->Append( "animSetList", e );
	Append( m_shots[ nShot ].clip, "rigs", rig );
	return rig;
}

void Session::AddToRig( int nShot, DmxElement *pAnimSet, DmxElement *pElement )
{
	DmxElement *rig = pElement ? RigOf( nShot, pAnimSet ) : NULL;
	if ( rig )
		Append( RigList( rig, pAnimSet ), "elementList", pElement );
}

DmxElement *Session::CreateRigHandle( int nShot, DmxElement *pAnimSet, const std::string &name, const Transform &world, bool bPosControl, bool bRotControl )
{
	BeginUndo( "Create rig handle" );
	DmxElement *h = CreateDag( doc, "DmeRigHandle", name, world );
	PlaceInScene( nShot, "Rig Handles", h );
	DmxElement *root = pAnimSet->Elem( "rootControlGroup" );
	DmxElement *loose = NULL;
	const std::vector<DmxElement *> &groups = root->Elems( "children" );
	for ( size_t i = 0; i < groups.size(); ++i )
	{
		if ( groups[i] && groups[i]->name == "Rig" )
			loose = groups[i];
	}
	if ( !loose )
	{
		loose = CreateControlGroup( doc, "Rig" );
		Append( root, "children", loose );
		AddToRig( nShot, pAnimSet, loose );
	}
	DmxElement *c = AddTransformControl( nShot, loose, pAnimSet, name, h->Elem( "transform" ), bPosControl, bRotControl );
	c->SetElem( "rigDag", h );
	AddToRig( nShot, pAnimSet, h );
	AddToRig( nShot, pAnimSet, c );
	Attach();
	m_active = nShot;
	EndUndo();
	return h;
}

DmxElement *Session::AddRotationConstraint( const std::string &name )
{
	DmxElement *op = doc.Create( s_ConstraintTypes[ CONSTRAINT_ROTATION ], name );
	DmxElement *s = doc.Create( "DmeConstraintSlave", name );
	s->SetElem( "target", NULL );
	op->SetElem( "slave", s );
	op->Array( "targets", DMX_ELEMENT );
	op->Array( "axies", DMX_VECTOR3 );
	op->Array( "rotations", DMX_FLOAT );
	return op;
}

DmxElement *Session::AddConstraint( int nShot, DmxElement *pAnimSet, int nType, const std::vector<DmxElement *> &targets, DmxElement *pSlave,
	DmxElement *pChainEnd, DmxElement *pPoleTarget, const Vec3 &pole, bool bKeepOffset, float flWeight, bool bControls )
{
	if ( nType < 0 || nType >= CONSTRAINT_ROTATION || !pSlave || !TransformOf( pSlave ) || targets.empty() )
		return NULL;
	BeginUndo( "Add constraint" );
	m_active = nShot;
	EnsureNodes();
	static const char *names[] = { "point", "orient", "parent", "aim", "ik", "" };

	// One more target for the constraint that's there already
	DmxElement *op = NULL;
	const std::vector<DmxElement *> &ops = pAnimSet->Elems( "operators" );
	for ( size_t i = 0; i < ops.size() && !op; ++i )
	{
		if ( ops[i] && ops[i]->type == s_ConstraintTypes[ nType ] && SlaveOf( ops[i] ) == pSlave )
			op = ops[i];
	}
	DmxElement *mid = NULL;
	if ( nType == CONSTRAINT_IK )
	{
		// The joint between start and end: the last one before the end
		std::map<const DmxElement *, const DmxElement *>::iterator it = m_parents.find( TransformOf( pChainEnd ) );
		const DmxElement *t = it != m_parents.end() ? it->second : NULL;
		std::vector<DmxElement *> dags = AnimSetDags( nShot, pAnimSet );
		EnsureNodes();
		for ( size_t i = 0; t && i < dags.size(); ++i )
		{
			if ( TransformOf( dags[i] ) == t )
				mid = dags[i];
		}
		it = mid ? m_parents.find( t ) : m_parents.end();
		if ( it == m_parents.end() || it->second != TransformOf( pSlave ) )
		{
			EndUndo();
			return NULL;		// only chains of two bones
		}
	}
	if ( !op )
	{
		std::string name = std::string( names[ nType ] ) + "Constraint_" + pSlave->name;
		op = doc.Create( s_ConstraintTypes[ nType ], name );
		DmxElement *s = doc.Create( "DmeConstraintSlave", pSlave->name );
		s->SetElem( "target", pSlave );
		Transform rest = ReadTransform( TransformOf( pSlave ) );
		SetVec3( s, "position", rest.pos );
		SetQuat( s, "orientation", rest.rot );
		op->SetElem( "slave", s );
		op->Array( "targets", DMX_ELEMENT );
		Append( pAnimSet, "operators", op );
		AddToRig( nShot, pAnimSet, op );
	}

	Transform slave, parent;
	WorldTransform( pSlave, slave );
	Vec3 aim;
	DmxElement *last = NULL;
	for ( size_t i = 0; i < targets.size(); ++i )
	{
		Transform t;
		if ( !targets[i] || !WorldTransform( targets[i], t ) )
			continue;
		aim = aim + t.pos * ( 1.0f / targets.size() );
		last = doc.Create( "DmeConstraintTarget", targets[i]->name );
		last->SetElem( "target", targets[i] );
		last->SetFloat( "targetWeight", flWeight );
		Vec3 vOffset;
		Quat qOffset;
		if ( bKeepOffset )
		{
			Transform rel = Concat( Inverse( t ), slave );
			qOffset = rel.rot;
			vOffset = nType == CONSTRAINT_PARENT ? rel.pos : slave.pos - t.pos;
			if ( nType == CONSTRAINT_IK )
			{
				Transform end;
				WorldTransform( pChainEnd, end );
				vOffset = end.pos - t.pos;
			}
			else if ( nType == CONSTRAINT_AIM )
				vOffset = Vec3();
		}
		SetVec3( last, "vecOffset", vOffset );
		SetQuat( last, "oOffset", qOffset );
		Append( op, "targets", last );
		if ( bControls )
		{
			DmxElement *root = pAnimSet->Elem( "rootControlGroup" ), *weights = NULL;
			const std::vector<DmxElement *> &groups = root->Elems( "children" );
			for ( size_t g = 0; g < groups.size(); ++g )
			{
				if ( groups[g] && groups[g]->name == "RigConstraints" )
					weights = groups[g];
			}
			if ( !weights )
			{
				weights = CreateControlGroup( doc, "RigConstraints" );
				Append( root, "children", weights );
				AddToRig( nShot, pAnimSet, weights );
			}
			std::string name = pSlave->name + " - " + names[ nType ] + " weight";
			if ( op->Elems( "targets" ).size() > 1 )
				name = pSlave->name + " - " + targets[i]->name + " " + names[ nType ] + " weight";
			AddValueControl( nShot, weights, pAnimSet, name, flWeight, last, "targetWeight", NULL );
			AddToRig( nShot, pAnimSet, weights->Elems( "controls" ).back() );
		}
		AddToRig( nShot, pAnimSet, last );
	}
	if ( nType == CONSTRAINT_AIM )
	{
		SetVec3( op, "upVector", Vec3( 0, 0, 1 ) );
		op->SetElem( "upSpaceTarget", NULL );
		SetQuat( op, "aimOffset", bKeepOffset ? Normalized( QuatMul( Conjugate( Basis( aim - slave.pos, Vec3( 0, 0, 1 ) ) ), slave.rot ) ) : Quat() );
	}
	if ( nType == CONSTRAINT_IK && last )
	{
		op->SetElem( "startJoint", pSlave );
		op->SetElem( "midJoint", mid );
		op->SetElem( "endJoint", pChainEnd );
		op->SetElem( "pvTarget", pPoleTarget );
		SetVec3( op, "poleVector", pole );

		// How the bones are twisted in this pose
		Transform m, e, pv;
		WorldTransform( mid, m );
		WorldTransform( pChainEnd, e );
		Vec3 towards = pPoleTarget && WorldTransform( pPoleTarget, pv ) ? pv.pos : slave.pos + pole;
		Vec3 goal = bKeepOffset ? e.pos : aim;
		IKPose ik = SolveIK( slave.pos, goal, towards, Length( ReadTransform( TransformOf( mid ) ).pos ), Length( ReadTransform( TransformOf( pChainEnd ) ).pos ) );
		SetQuat( op, "startOffset", Normalized( QuatMul( Conjugate( Basis( ik.mid - slave.pos, ik.normal ) ), slave.rot ) ) );
		SetQuat( op, "midOffset", Normalized( QuatMul( Conjugate( Basis( ik.end - ik.mid, ik.normal ) ), m.rot ) ) );
	}

	// Channels and programs are out of date now. Take effect right away.
	Attach();
	m_active = nShot;
	Operator run;
	if ( ReadConstraint( op, run ) )
		RunConstraint( *run.constraint );
	EndUndo();
	return last;
}

void Session::RemoveConstraints( int nShot, const std::vector<DmxElement *> &dags )
{
	// They can be in any animation set of the shot
	BeginUndo( "Remove constraints" );
	const std::vector<DmxElement *> &sets = m_shots[ nShot ].clip->Elems( "animationSets" );
	std::set<const DmxElement *> gone;
	for ( size_t s = 0; s < sets.size(); ++s )
	{
		DmxAttr *ops = sets[s] ? sets[s]->Find( "operators" ) : NULL;
		if ( !ops )
			continue;
		std::vector<DmxElement *> keep;
		for ( size_t i = 0; i < ops->elems.size(); ++i )
		{
			DmxElement *e = ops->elems[i];
			if ( ConstraintTypeOf( e ) >= 0 && std::find( dags.begin(), dags.end(), SlaveOf( e ) ) != dags.end() )
				gone.insert( e );
			else
				keep.push_back( e );
		}
		if ( keep.size() != ops->elems.size() )
		{
			Touch( ops );
			ops->elems = keep;
		}
	}
	Attach();
	m_active = nShot;
	EndUndo();
}

static void MoveOut( Session &s, DmxElement *g, const std::set<const DmxElement *> &rig, DmxElement *pRoot, int nDepth )
{
	// Groups and controls that were there before the rig go back to the top
	const std::vector<DmxElement *> children = g->Elems( "children" );
	for ( size_t i = 0; i < children.size() && nDepth < 64; ++i )
	{
		if ( !children[i] )
			continue;
		if ( rig.count( children[i] ) )
			MoveOut( s, children[i], rig, pRoot, nDepth + 1 );
		else if ( g != pRoot )
		{
			s.Touch( g->Find( "children" ) );
			Erase( g->Find( "children" )->elems, children[i] );
			s.Touch( pRoot->Array( "children", DMX_ELEMENT ) );
			pRoot->Append( "children", children[i] );
		}
	}
	const std::vector<DmxElement *> controls = g->Elems( "controls" );
	for ( size_t i = 0; i < controls.size(); ++i )
	{
		if ( controls[i] && g != pRoot && !rig.count( controls[i] ) )
		{
			s.Touch( pRoot->Array( "controls", DMX_ELEMENT ) );
			pRoot->Append( "controls", controls[i] );
		}
	}
}

static void Prune( Session &s, DmxElement *g, const std::set<const DmxElement *> &rig, int nDepth )
{
	static const char *lists[] = { "children", "controls" };
	for ( int l = 0; l < 2; ++l )
	{
		DmxAttr *a = g->Find( lists[l] );
		if ( !a )
			continue;
		std::vector<DmxElement *> keep;
		for ( size_t i = 0; i < a->elems.size(); ++i )
		{
			if ( !rig.count( a->elems[i] ) )
				keep.push_back( a->elems[i] );
		}
		if ( keep.size() != a->elems.size() )
		{
			s.Touch( a );
			a->elems = keep;
		}
		for ( size_t i = 0; l == 0 && i < keep.size() && nDepth < 64; ++i )
		{
			if ( keep[i] )
				Prune( s, keep[i], rig, nDepth + 1 );
		}
	}
}

bool Session::RemoveRig( int nShot, DmxElement *pAnimSet )
{
	DmxElement *rig = RigOf( nShot, pAnimSet );
	if ( !rig )
		return false;
	BeginUndo( "Remove rig" );
	m_active = nShot;
	const DmxElement *list = RigList( rig, pAnimSet );
	std::set<const DmxElement *> gone( list->Elems( "elementList" ).begin(), list->Elems( "elementList" ).end() );
	gone.erase( NULL );

	// What it drives keeps moving the same way, as plain animation
	std::vector<DmxElement *> driven;
	const std::vector<DmxElement *> ops = pAnimSet->Elems( "operators" );
	for ( size_t i = 0; i < ops.size(); ++i )
	{
		int nType = ConstraintTypeOf( ops[i] );
		if ( nType < 0 || !gone.count( ops[i] ) )
			continue;
		DmxElement *joints[2] = { SlaveOf( ops[i] ), nType == CONSTRAINT_IK ? ops[i]->Elem( "midJoint" ) : NULL };
		for ( int k = 0; k < 2; ++k )
		{
			if ( joints[k] && !gone.count( joints[k] ) && std::find( driven.begin(), driven.end(), joints[k] ) == driven.end() )
				driven.push_back( joints[k] );
		}
	}
	BakeDags( nShot, driven );

	DmxAttr *a = pAnimSet->Find( "operators" );
	if ( a )
		Touch( a );
	for ( std::set<const DmxElement *>::iterator it = gone.begin(); a && it != gone.end(); ++it )
		Erase( a->elems, *it );
	a = pAnimSet->Find( "controls" );
	if ( a )
		Touch( a );
	for ( std::set<const DmxElement *>::iterator it = gone.begin(); a && it != gone.end(); ++it )
		Erase( a->elems, *it );

	std::set<const DmxElement *> transforms;
	for ( std::set<const DmxElement *>::iterator it = gone.begin(); it != gone.end(); ++it )
	{
		if ( ( *it )->type == "DmeRigHandle" )
			transforms.insert( ( *it )->Elem( "transform" ) );
	}
	ClipOf( nShot, NULL );
	std::map<const DmxElement *, DmxElement *> clips = m_clips;
	for ( std::map<const DmxElement *, DmxElement *>::iterator it = clips.begin(); it != clips.end(); ++it )
	{
		const DmxElement *to = it->first->Elem( "toElement" ), *from = it->first->Elem( "fromElement" );
		if ( gone.count( it->first ) || gone.count( to ) || transforms.count( to ) || ( from && gone.count( from ) ) )
		{
			DmxAttr *channels = it->second->Find( "channels" );
			Touch( channels );
			Erase( channels->elems, it->first );
		}
	}
	DmxElement *scene = m_shots[ nShot ].clip->Elem( "scene" );
	for ( std::set<const DmxElement *>::iterator it = gone.begin(); scene && it != gone.end(); ++it )
	{
		if ( ( *it )->type == "DmeRigHandle" )
			RemoveFromTree( *this, scene, *it, 0 );
	}
	DmxElement *root = pAnimSet->Elem( "rootControlGroup" );
	if ( root )
	{
		MoveOut( *this, root, gone, root, 0 );
		Prune( *this, root, gone, 0 );
		const DmxAttr *hidden = list->Find( "hiddenGroups" );
		const std::vector<DmxElement *> &groups = root->Elems( "children" );
		for ( size_t i = 0; hidden && i < groups.size(); ++i )
		{
			if ( groups[i] && std::find( hidden->strings.begin(), hidden->strings.end(), groups[i]->name ) != hidden->strings.end() )
			{
				Touch( groups[i]->Get( "visible", DMX_BOOL ) );
				groups[i]->SetBool( "visible", true );
			}
		}
	}
	a = m_shots[ nShot ].clip->Find( "rigs" );
	Touch( a );
	Erase( a->elems, rig );
	Attach();
	m_active = nShot;
	EndUndo();
	return true;
}

//-----------------------------------------------------------------------------
// Locks. Constraints that belong to a rig are not locks.
//-----------------------------------------------------------------------------
static int LockParts( int nType )
{
	return nType == CONSTRAINT_POINT ? 1 : ( nType == CONSTRAINT_ORIENT ? 2 : ( nType == CONSTRAINT_PARENT ? 3 : 0 ) );
}

int Session::LockState( int nShot, const DmxElement *pTransform ) const
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() || !pTransform )
		return 0;
	int nParts = 0;
	const std::vector<DmxElement *> &sets = m_shots[ nShot ].clip->Elems( "animationSets" );
	for ( size_t s = 0; s < sets.size(); ++s )
	{
		if ( !sets[s] )
			continue;
		const DmxElement *rig = RigOf( nShot, sets[s] );
		const std::vector<DmxElement *> *own = rig ? &RigList( rig, sets[s] )->Elems( "elementList" ) : NULL;
		const std::vector<DmxElement *> &ops = sets[s]->Elems( "operators" );
		for ( size_t i = 0; i < ops.size(); ++i )
		{
			if ( ops[i] && LockParts( ConstraintTypeOf( ops[i] ) ) && TransformOf( SlaveOf( ops[i] ) ) == pTransform &&
				 ( !own || std::find( own->begin(), own->end(), ops[i] ) == own->end() ) )
				nParts |= LockParts( ConstraintTypeOf( ops[i] ) );
		}
	}
	return nParts;
}

DmxElement *Session::DagOf( int nShot, const DmxElement *pTransform )
{
	const std::vector<DmxElement *> sets = m_shots[ nShot ].clip->Elems( "animationSets" );
	for ( size_t s = 0; s < sets.size(); ++s )
	{
		std::vector<DmxElement *> dags = sets[s] ? AnimSetDags( nShot, sets[s] ) : std::vector<DmxElement *>();
		for ( size_t i = 0; i < dags.size(); ++i )
		{
			if ( TransformOf( dags[i] ) == pTransform )
				return dags[i];
		}
	}
	return NULL;
}

bool Session::Lock( int nShot, DmxElement *pAnimSet, DmxElement *pTransform, DmxElement *pTo, int nParts )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() || !pAnimSet || !pTransform || pTransform == pTo || !( nParts & 3 ) )
		return false;
	DmxElement *slave = DagOf( nShot, pTransform ), *target = pTo ? DagOf( nShot, pTo ) : m_shots[ nShot ].clip->Elem( "scene" );
	if ( !slave || !target )
		return false;

	// Not onto something that moves along with it
	m_active = nShot;
	EnsureNodes();
	const DmxElement *t = TransformOf( target );
	for ( int nDepth = 0; t && nDepth < 256; ++nDepth )
	{
		if ( t == pTransform )
			return false;
		std::map<const DmxElement *, const DmxElement *>::const_iterator it = m_parents.find( t );
		t = it != m_parents.end() ? it->second : NULL;
	}

	BeginUndo( "Lock" );
	if ( LockState( nShot, pTransform ) & nParts )
		Unlock( nShot, pTransform, nParts );
	nParts &= 3;
	std::vector<DmxElement *> targets( 1, target );
	int nType = nParts == 3 ? CONSTRAINT_PARENT : ( nParts == 1 ? CONSTRAINT_POINT : CONSTRAINT_ORIENT );
	bool bOk = AddConstraint( nShot, pAnimSet, nType, targets, slave, NULL, NULL, Vec3(), true, 1.0f, false ) != NULL;
	EndUndo();
	return bOk;
}

bool Session::Unlock( int nShot, DmxElement *pTransform, int nParts )
{
	int nState = LockState( nShot, pTransform );
	DmxElement *slave = nState & nParts ? DagOf( nShot, pTransform ) : NULL;
	if ( !slave )
		return false;
	BeginUndo( "Unlock" );
	BakeDags( nShot, std::vector<DmxElement *>( 1, slave ) );
	const std::vector<DmxElement *> sets = m_shots[ nShot ].clip->Elems( "animationSets" );
	for ( size_t s = 0; s < sets.size(); ++s )
	{
		DmxAttr *ops = sets[s] ? sets[s]->Find( "operators" ) : NULL;
		const DmxElement *rig = sets[s] ? RigOf( nShot, sets[s] ) : NULL;
		const std::vector<DmxElement *> *own = rig ? &RigList( rig, sets[s] )->Elems( "elementList" ) : NULL;
		for ( size_t i = 0; ops && i < ops->elems.size(); ++i )
		{
			DmxElement *op = ops->elems[i];
			int nLocks = op ? LockParts( ConstraintTypeOf( op ) ) : 0;
			if ( !( nLocks & nParts ) || SlaveOf( op ) != slave || ( own && std::find( own->begin(), own->end(), op ) != own->end() ) )
				continue;
			Touch( ops );
			if ( nLocks & ~nParts )
			{
				// Half of a complete lock stays
				DmxElement *half = doc.Create( s_ConstraintTypes[ nParts == 1 ? CONSTRAINT_ORIENT : CONSTRAINT_POINT ], op->name );
				half->attrs = op->attrs;
				if ( nParts == 2 )
				{
					// Points are offset in the world, not in the space of the target
					Transform to, at;
					const std::vector<DmxElement *> &targets = op->Elems( "targets" );
					if ( !targets.empty() && targets[0] && WorldTransform( targets[0]->Elem( "target" ), to ) && WorldTransform( slave, at ) )
					{
						Touch( targets[0]->Get( "vecOffset", DMX_VECTOR3 ) );
						SetVec3( targets[0], "vecOffset", at.pos - to.pos );
					}
				}
				ops->elems[i] = half;
			}
			else
				ops->elems.erase( ops->elems.begin() + i-- );
		}
	}
	Attach();
	m_active = nShot;
	EndUndo();
	return true;
}

//-----------------------------------------------------------------------------
// Imported animation and materials
//-----------------------------------------------------------------------------
int Session::ImportAnimation( int nShot, DmxElement *pModel, int nTime, const AnimClip &clip )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() || !pModel || clip.times.empty() )
		return 0;
	const Shot s = m_shots[ nShot ];
	std::map<std::string, int> index;
	for ( size_t i = 0; i < clip.bones.size(); ++i )
		index[ Lower( clip.bones[i] ) ] = (int)i;
	const std::vector<DmxElement *> bones = pModel->Elems( "bones" );
	BeginUndo( "Import animation" );
	int nMatched = 0;
	for ( size_t b = 0; b < bones.size(); ++b )
	{
		DmxElement *t = TransformOf( bones[b] );
		std::map<std::string, int>::iterator it = t ? index.find( Lower( BoneName( bones[b]->name ) ) ) : index.end();
		if ( it == index.end() )
			continue;
		++nMatched;
		std::vector<int> times;
		std::vector<float> pos, rot;
		for ( size_t i = 0; i < clip.times.size(); ++i )
		{
			int nAt = nTime + clip.times[i];
			if ( nAt < s.start || nAt > s.start + s.duration )
				continue;
			const Transform &l = clip.poses[i][ it->second ];
			const float p[3] = { l.pos.x, l.pos.y, l.pos.z }, r[4] = { l.rot.x, l.rot.y, l.rot.z, l.rot.w };
			times.push_back( nAt );
			pos.insert( pos.end(), p, p + 3 );
			rot.insert( rot.end(), r, r + 4 );
		}
		ReplaceKeys( nShot, t, false, times, pos );
		ReplaceKeys( nShot, t, true, times, rot );
	}
	EndUndo();
	return nMatched;
}

bool Session::AddOverrideMaterials( int nShot, DmxElement *pModel, const std::vector<std::string> &materials )
{
	if ( nShot < 0 || !pModel || materials.empty() || !pModel->Elems( "materials" ).empty() )
		return false;
	BeginUndo( "Add override materials" );
	Touch( pModel->Array( "materials", DMX_ELEMENT ) );
	for ( size_t i = 0; i < materials.size(); ++i )
	{
		size_t slash = materials[i].find_last_of( "/\\" );
		DmxElement *m = doc.Create( "DmeMaterial", slash == std::string::npos ? materials[i] : materials[i].substr( slash + 1 ) );
		m->SetStr( "mtlName", materials[i] );
		pModel->Append( "materials", m );
	}
	EndUndo();
	return true;
}

bool Session::RemoveOverrideMaterials( int nShot, DmxElement *pModel )
{
	DmxAttr *a = pModel ? pModel->Find( "materials" ) : NULL;
	if ( nShot < 0 || !a || a->type != DMX_ELEMENT + DMX_ARRAY_OFFSET || a->elems.empty() )
		return false;
	BeginUndo( "Remove override materials" );
	Touch( a );
	a->elems.clear();
	EndUndo();
	return true;
}

} // namespace sfm
