//========= Custom Source Filmmaker ============//
//
// Purpose: Making sessions: shots, objects and their animation sets.
//          Everything is laid out the way the original SFM does it.
//
//==============================================//
#include "session.h"
#include "session_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <set>

namespace sfm
{

DmxElement *CreateTransform( DmxDocument &doc, const std::string &name, const Transform &t )
{
	DmxElement *e = doc.Create( "DmeTransform", name );
	const float p[3] = { t.pos.x, t.pos.y, t.pos.z };
	const float r[4] = { t.rot.x, t.rot.y, t.rot.z, t.rot.w };
	e->SetVec( "position", DMX_VECTOR3, p );
	e->SetVec( "orientation", DMX_QUATERNION, r );
	return e;
}

DmxElement *CreateDag( DmxDocument &doc, const char *pszType, const std::string &name, const Transform &t )
{
	DmxElement *e = doc.Create( pszType, name );
	e->SetElem( "transform", CreateTransform( doc, name, t ) );
	e->SetElem( "shape", NULL );
	e->SetBool( "visible", true );
	e->Array( "children", DMX_ELEMENT );
	return e;
}

static DmxElement *CreateTrackGroup( DmxDocument &doc, const char *pszName )
{
	DmxElement *g = doc.Create( "DmeTrackGroup", pszName );
	g->Array( "tracks", DMX_ELEMENT );
	g->SetBool( "visible", true );
	g->SetBool( "mute", false );
	return g;
}

static DmxElement *CreateTrack( DmxDocument &doc, const char *pszName, int nClipType )
{
	DmxElement *t = doc.Create( "DmeTrack", pszName );
	t->Array( "children", DMX_ELEMENT );
	t->SetBool( "collapsed", true );
	t->SetBool( "mute", false );
	t->SetBool( "synched", true );
	t->SetInt( "clipType", nClipType );
	t->SetFloat( "volume", 1.0f );
	return t;
}

enum { CLIP_CHANNELS = 0, CLIP_SOUND = 1, CLIP_FX = 2, CLIP_FILM = 3 };	// DmeClipType_t

static DmxElement *CreateFilmClip( DmxDocument &doc, const std::string &name, const std::string &map, int nStart, int nDuration )
{
	DmxElement *c = doc.Create( "DmeFilmClip", name );
	c->SetElem( "timeFrame", CreateTimeFrame( doc, nStart, nDuration ) );
	c->SetBool( "mute", false );
	c->Array( "trackGroups", DMX_ELEMENT );
	c->SetElem( "materialOverlay", NULL );
	c->SetStr( "mapname", map );
	c->SetElem( "camera", NULL );
	c->Array( "monitorCameras", DMX_ELEMENT );
	c->SetElem( "scene", NULL );
	c->Array( "operators", DMX_ELEMENT );
	c->SetElem( "subClipTrackGroup", NULL );
	c->Array( "animationSets", DMX_ELEMENT );
	return c;
}

//-----------------------------------------------------------------------------
// Undo keeps copies of attributes. Elements are never freed while a document is
// open, so everything else (adding, removing, moving) is an attribute change too.
//-----------------------------------------------------------------------------
void Session::BeginUndo( const char *pszName )
{
	if ( m_undoDepth++ > 0 )
		return;
	m_undo.push_back( UndoEntry() );
	m_undo.back().name = pszName;
	m_touched.clear();
}

void Session::EndUndo()
{
	if ( m_undoDepth == 0 || --m_undoDepth > 0 )
		return;
	m_touched.clear();
	if ( m_undo.back().attrs.empty() )
	{
		m_undo.pop_back();
		return;
	}
	m_redo.clear();
	if ( m_undo.size() > 200 )
		m_undo.erase( m_undo.begin() );
}

void Session::Touch( DmxAttr *pAttr )
{
	++m_revision;
	if ( m_undoDepth > 0 && pAttr && m_touched.insert( std::make_pair( pAttr, true ) ).second )
		m_undo.back().attrs.push_back( std::make_pair( pAttr, *pAttr ) );
}

void Session::TouchElement( DmxElement *e )
{
	for ( size_t i = 0; i < e->attrs.size(); ++i )
		Touch( &e->attrs[i] );
}

void Session::RevertUndo()
{
	if ( m_undoDepth == 0 )
		return;
	UndoEntry &e = m_undo.back();
	for ( size_t i = 0; i < e.attrs.size(); ++i )
		*e.attrs[i].first = e.attrs[i].second;
	++m_revision;
}

void Session::Swap( UndoEntry &e )
{
	for ( size_t i = 0; i < e.attrs.size(); ++i )
		std::swap( *e.attrs[i].first, e.attrs[i].second );
}

bool Session::Undo()
{
	if ( m_undo.empty() || m_undoDepth > 0 )
		return false;
	m_redo.push_back( UndoEntry() );
	std::swap( m_redo.back(), m_undo.back() );
	m_undo.pop_back();
	Swap( m_redo.back() );
	Attach();
	return true;
}

bool Session::Redo()
{
	if ( m_redo.empty() || m_undoDepth > 0 )
		return false;
	m_undo.push_back( UndoEntry() );
	std::swap( m_undo.back(), m_redo.back() );
	m_redo.pop_back();
	Swap( m_undo.back() );
	Attach();
	return true;
}

void Session::Append( DmxElement *e, const char *pszAttr, DmxElement *pChild )
{
	Touch( e->Array( pszAttr, DMX_ELEMENT ) );
	e->Append( pszAttr, pChild );
}

//-----------------------------------------------------------------------------
// Shots
//-----------------------------------------------------------------------------
void Session::CreateNew( const std::string &name, const std::string &mapName, int nDuration )
{
	// Replaces the document's contents by loading an empty one, which also resets the header
	static const char s_Empty[] =
		"<!-- dmx encoding keyvalues2 1 format sfm_session 20 -->\n"
		"\"DmElement\" { \"name\" \"string\" \"session\" \"activeClip\" \"element\" \"\" "
		"\"miscBin\" \"element_array\" [ ] \"cameraBin\" \"element_array\" [ ] \"clipBin\" \"element_array\" [ ] }";
	ClearUndo();
	doc.Load( s_Empty, sizeof( s_Empty ) - 1 );

	DmxElement *movie = CreateFilmClip( doc, name, mapName, 0, 0 );
	DmxElement *film = CreateTrackGroup( doc, "subClipTrackGroup" );
	film->Append( "tracks", CreateTrack( doc, "Film", CLIP_FILM ) );
	movie->SetElem( "subClipTrackGroup", film );
	DmxElement *sound = CreateTrackGroup( doc, "Sound" );
	sound->Append( "tracks", CreateTrack( doc, "Dialog", CLIP_SOUND ) );
	sound->Append( "tracks", CreateTrack( doc, "Music", CLIP_SOUND ) );
	sound->Append( "tracks", CreateTrack( doc, "Effects", CLIP_SOUND ) );
	movie->Append( "trackGroups", sound );
	doc.root->SetElem( "activeClip", movie );
	doc.root->Append( "clipBin", movie );
	Attach();
	AddShot( "shot1", mapName, nDuration );
	ClearUndo();
}

static DmxElement *FilmTrack( DmxDocument &doc )
{
	DmxElement *movie = doc.root ? doc.root->Elem( "activeClip" ) : NULL;
	DmxElement *film = movie ? movie->Elem( "subClipTrackGroup" ) : NULL;
	const std::vector<DmxElement *> *tracks = film ? &film->Elems( "tracks" ) : NULL;
	return tracks && !tracks->empty() ? tracks->front() : NULL;
}

int Session::AddShot( const std::string &name, const std::string &mapName, int nDuration )
{
	DmxElement *track = FilmTrack( doc );
	if ( !track || nDuration <= 0 )
		return -1;

	int nStart = 0;
	for ( size_t i = 0; i < m_shots.size(); ++i )
		nStart = std::max( nStart, m_shots[i].start + m_shots[i].duration );

	BeginUndo( "Add shot" );
	DmxElement *shot = CreateFilmClip( doc, name, mapName, nStart, nDuration );
	shot->SetElem( "scene", CreateDag( doc, "DmeDag", "scene", Transform() ) );
	DmxElement *group = CreateTrackGroup( doc, "channelTrackGroup" );
	group->Append( "tracks", CreateTrack( doc, "animSetEditorChannels", CLIP_CHANNELS ) );
	shot->Append( "trackGroups", group );

	Append( track, "children", shot );
	DmxElement *frame = doc.root->Elem( "activeClip" )->Elem( "timeFrame" );
	Touch( frame->Find( "duration" ) );
	frame->SetTime( "duration", nStart + nDuration );
	Attach();
	int nShot = (int)m_shots.size() - 1;
	SetShotCamera( nShot, AddCamera( nShot, "camera1" ) );
	EndUndo();
	return nShot;
}

// Copies an element and everything below it
static DmxElement *DeepCopy( DmxDocument &doc, DmxElement *pRoot )
{
	std::map<const DmxElement *, DmxElement *> copies;
	std::vector<DmxElement *> todo( 1, pRoot );
	copies[ pRoot ] = doc.Create( pRoot->type.c_str(), pRoot->name );
	while ( !todo.empty() )
	{
		DmxElement *from = todo.back();
		todo.pop_back();
		DmxElement *to = copies[ from ];
		to->attrs = from->attrs;
		for ( size_t a = 0; a < to->attrs.size(); ++a )
		{
			std::vector<DmxElement *> &refs = to->attrs[a].elems;
			for ( size_t r = 0; r < refs.size(); ++r )
			{
				if ( !refs[r] || refs[r]->external )
					continue;
				DmxElement *&copy = copies[ refs[r] ];
				if ( !copy )
				{
					copy = doc.Create( refs[r]->type.c_str(), refs[r]->name );
					todo.push_back( refs[r] );
				}
				refs[r] = copy;
			}
		}
	}
	return copies[ pRoot ];
}

bool Session::SplitShot( int nShot, int nTime )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() )
		return false;
	Shot s = m_shots[ nShot ];
	if ( nTime <= s.start || nTime >= s.start + s.duration )
		return false;

	BeginUndo( "Split shot" );
	DmxElement *second = DeepCopy( doc, s.clip );
	// SFM numbers its shots
	for ( int n = 2; ; ++n )
	{
		char sz[32];
		snprintf( sz, sizeof( sz ), "shot%d", n );
		bool bUsed = false;
		for ( size_t i = 0; i < m_shots.size() && !bUsed; ++i )
			bUsed = m_shots[i].clip->name == sz;
		if ( !bUsed )
		{
			second->name = sz;
			break;
		}
	}
	int nInside = TimeFrame( s.clip ).ToChild( nTime );
	DmxElement *tf = second->Elem( "timeFrame" );
	tf->SetTime( "start", nTime );
	tf->SetTime( "duration", s.start + s.duration - nTime );
	tf->SetTime( "offset", nInside );
	DmxElement *first = s.clip->Elem( "timeFrame" );
	Touch( first->Find( "duration" ) );
	first->SetTime( "duration", nTime - s.start );

	const DmxElement *movie = doc.root->Elem( "activeClip" );
	const std::vector<DmxElement *> &tracks = movie->Elem( "subClipTrackGroup" )->Elems( "tracks" );
	for ( size_t t = 0; t < tracks.size(); ++t )
	{
		DmxAttr *children = tracks[t] ? tracks[t]->Find( "children" ) : NULL;
		if ( !children )
			continue;
		std::vector<DmxElement *>::iterator it = std::find( children->elems.begin(), children->elems.end(), s.clip );
		if ( it == children->elems.end() )
			continue;
		size_t i = it - children->elems.begin();
		Touch( children );
		children->elems.insert( children->elems.begin() + i + 1, second );
	}
	Attach();
	EndUndo();
	return true;
}

bool Session::SetShotDuration( int nShot, int nDuration )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() || nDuration < TIME_UNITS_PER_SECOND / 100 )
		return false;
	BeginUndo( "Change shot length" );
	int nEnd = m_shots[ nShot ].start + m_shots[ nShot ].duration;
	int nChange = nDuration - m_shots[ nShot ].duration;
	for ( size_t i = 0; i < m_shots.size(); ++i )
	{
		DmxElement *tf = m_shots[i].clip->Elem( "timeFrame" );
		if ( !tf )
			continue;
		if ( (int)i == nShot )
		{
			Touch( tf->Find( "duration" ) );
			tf->SetTime( "duration", nDuration );
		}
		else if ( m_shots[i].start >= nEnd )
		{
			Touch( tf->Find( "start" ) );
			tf->SetTime( "start", m_shots[i].start + nChange );
		}
	}
	DmxElement *frame = doc.root->Elem( "activeClip" )->Elem( "timeFrame" );
	if ( frame && frame->Find( "duration" ) )
	{
		Touch( frame->Find( "duration" ) );
		frame->SetTime( "duration", std::max( frame->Int( "duration" ) + nChange, 1 ) );
	}
	Attach();
	EndUndo();
	return true;
}

bool Session::RemoveShot( int nShot )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() || m_shots.size() < 2 )
		return false;
	Shot s = m_shots[ nShot ];
	BeginUndo( "Delete shot" );
	const std::vector<DmxElement *> &tracks = doc.root->Elem( "activeClip" )->Elem( "subClipTrackGroup" )->Elems( "tracks" );
	for ( size_t t = 0; t < tracks.size(); ++t )
	{
		DmxAttr *children = tracks[t] ? tracks[t]->Find( "children" ) : NULL;
		if ( children )
		{
			Touch( children );
			Erase( children->elems, s.clip );
		}
	}
	int nEnd = 0;
	for ( size_t i = 0; i < m_shots.size(); ++i )
	{
		if ( (int)i == nShot )
			continue;
		DmxElement *tf = m_shots[i].clip->Elem( "timeFrame" );
		int nStart = m_shots[i].start;
		if ( tf && nStart >= s.start + s.duration )
		{
			nStart -= s.duration;
			Touch( tf->Find( "start" ) );
			tf->SetTime( "start", nStart );
		}
		nEnd = std::max( nEnd, nStart + m_shots[i].duration );
	}
	DmxElement *frame = doc.root->Elem( "activeClip" )->Elem( "timeFrame" );
	Touch( frame->Find( "duration" ) );
	frame->SetTime( "duration", nEnd );
	Attach();
	EndUndo();
	return true;
}

//-----------------------------------------------------------------------------
// Channels
//-----------------------------------------------------------------------------
static const struct { int type; const char *name; } s_LogTypes[] =
{
	{ DMX_FLOAT,		"DmeFloatLog" },
	{ DMX_VECTOR3,		"DmeVector3Log" },
	{ DMX_QUATERNION,	"DmeQuaternionLog" },
};

DmxElement *Session::FindOrCreateChannel( int nShot, DmxElement *pTarget, const char *pszAttr, int nBaseType, const std::string &clipName )
{
	DmxElement *pShot = m_shots[ nShot ].clip;
	DmxElement *pTrack = NULL, *pClip = NULL;
	const std::vector<DmxElement *> &groups = pShot->Elems( "trackGroups" );
	for ( size_t g = 0; g < groups.size(); ++g )
	{
		if ( !groups[g] )
			continue;
		const std::vector<DmxElement *> &tracks = groups[g]->Elems( "tracks" );
		for ( size_t t = 0; t < tracks.size(); ++t )
		{
			if ( !tracks[t] )
				continue;
			bool bEditor = tracks[t]->name == "animSetEditorChannels";
			if ( bEditor )
				pTrack = tracks[t];
			const std::vector<DmxElement *> &clips = tracks[t]->Elems( "children" );
			for ( size_t c = 0; c < clips.size(); ++c )
			{
				if ( !IsType( clips[c], "DmeChannelsClip" ) )
					continue;
				if ( bEditor && clips[c]->name == clipName )
					pClip = clips[c];
				const std::vector<DmxElement *> &channels = clips[c]->Elems( "channels" );
				for ( size_t k = 0; k < channels.size(); ++k )
				{
					if ( channels[k] && channels[k]->Elem( "toElement" ) == pTarget && channels[k]->Str( "toAttribute" ) == pszAttr )
						return channels[k];
				}
			}
		}
	}

	const char *pszLog = NULL;
	for ( size_t i = 0; i < sizeof( s_LogTypes ) / sizeof( s_LogTypes[0] ); ++i )
	{
		if ( s_LogTypes[i].type == nBaseType )
			pszLog = s_LogTypes[i].name;
	}
	const DmxAttr *pCurrent = pTarget->Find( pszAttr );
	if ( !pszLog || !pCurrent || pCurrent->type != nBaseType )
		return NULL;

	if ( !pTrack )
	{
		DmxElement *group = CreateTrackGroup( doc, "channelTrackGroup" );
		pTrack = CreateTrack( doc, "animSetEditorChannels", CLIP_CHANNELS );
		group->Append( "tracks", pTrack );
		Append( pShot, "trackGroups", group );
	}
	if ( !pClip )
	{
		// One channels clip per animated object. It spans the part of the shot that is used.
		TimeFrame shot( pShot );
		int nEnd = shot.offset + (int)( shot.duration * shot.scale + 0.5f );
		pClip = doc.Create( "DmeChannelsClip", clipName );
		pClip->SetElem( "timeFrame", CreateTimeFrame( doc, 0, std::max( nEnd, 1 ) ) );
		pClip->SetBool( "mute", false );
		pClip->Array( "channels", DMX_ELEMENT );
		Append( pTrack, "children", pClip );
	}

	std::string name = pTarget->name + "_" + pszAttr;
	DmxElement *layer = doc.Create( ( std::string( pszLog ) + "Layer" ).c_str(), name );
	layer->Array( "times", DMX_TIME );
	layer->Array( "curvetypes", DMX_INT );
	layer->Array( "values", nBaseType );
	DmxElement *log = doc.Create( pszLog, name );
	log->Append( "layers", layer );
	log->SetElem( "curveinfo", NULL );
	log->SetBool( "usedefaultvalue", true );		// what a control without keys shows
	*log->Get( "defaultvalue", nBaseType ) = *pCurrent;
	log->attrs.back().name = "defaultvalue";

	DmxElement *ch = doc.Create( "DmeChannel", name );
	ch->SetElem( "fromElement", NULL );
	ch->SetStr( "fromAttribute", "" );
	ch->SetInt( "fromIndex", 0 );
	ch->SetElem( "toElement", pTarget );
	ch->SetStr( "toAttribute", pszAttr );
	ch->SetInt( "toIndex", 0 );
	ch->SetInt( "mode", CHANNEL_PLAY );
	ch->SetElem( "log", log );
	Append( pClip, "channels", ch );
	return ch;
}

//-----------------------------------------------------------------------------
// Animation sets
//-----------------------------------------------------------------------------
DmxElement *CreateControlGroup( DmxDocument &doc, const std::string &name )
{
	DmxElement *g = doc.Create( "DmeControlGroup", name );
	g->Array( "children", DMX_ELEMENT );
	g->Array( "controls", DMX_ELEMENT );
	g->SetColor( "groupColor", 0, 128, 255, 255 );
	g->SetColor( "controlColor", 200, 200, 200, 255 );
	g->SetBool( "visible", true );
	g->SetBool( "selectable", true );
	g->SetBool( "snappable", true );
	return g;
}

DmxElement *Session::CreateAnimSet( int nShot, const std::string &name, const char *pszTargetAttr, DmxElement *pTarget )
{
	DmxElement *set = doc.Create( "DmeAnimationSet", name );
	set->Array( "controls", DMX_ELEMENT );
	set->Array( "presetGroups", DMX_ELEMENT );
	set->Array( "operators", DMX_ELEMENT );
	set->SetElem( "rootControlGroup", CreateControlGroup( doc, "rootGroup" ) );
	set->SetElem( pszTargetAttr, pTarget );
	Append( m_shots[ nShot ].clip, "animationSets", set );
	return set;
}

DmxElement *Session::AddTransformControl( int nShot, DmxElement *pGroup, DmxElement *pSet, const std::string &name, DmxElement *pTransform, bool bPos, bool bRot )
{
	DmxElement *c = doc.Create( "DmeTransformControl", name );
	Transform t = ReadTransform( pTransform );
	const float p[3] = { t.pos.x, t.pos.y, t.pos.z };
	const float r[4] = { t.rot.x, t.rot.y, t.rot.z, t.rot.w };
	c->SetVec( "valuePosition", DMX_VECTOR3, p );
	c->SetVec( "valueOrientation", DMX_QUATERNION, r );
	DmxElement *cp = bPos ? FindOrCreateChannel( nShot, pTransform, "position", DMX_VECTOR3, pSet->name ) : NULL;
	DmxElement *cr = bRot ? FindOrCreateChannel( nShot, pTransform, "orientation", DMX_QUATERNION, pSet->name ) : NULL;
	c->SetElem( "positionChannel", cp );
	c->SetElem( "orientationChannel", cr );
	if ( cp )
	{
		cp->SetElem( "fromElement", c );
		cp->SetStr( "fromAttribute", "valuePosition" );
	}
	if ( cr )
	{
		cr->SetElem( "fromElement", c );
		cr->SetStr( "fromAttribute", "valueOrientation" );
	}
	Append( pSet, "controls", c );
	Append( pGroup, "controls", c );
	return c;
}

void Session::AddValueControl( int nShot, DmxElement *pGroup, DmxElement *pSet, const std::string &name, float flDefault,
	DmxElement *pLeft, const char *pszAttr, DmxElement *pRight )
{
	DmxElement *c = doc.Create( "DmElement", name );
	c->SetFloat( "value", flDefault );
	c->SetFloat( "defaultValue", flDefault );
	pLeft->SetFloat( pszAttr, flDefault );
	DmxElement *l = FindOrCreateChannel( nShot, pLeft, pszAttr, DMX_FLOAT, pSet->name );
	l->SetElem( "fromElement", c );
	if ( pRight )
	{
		c->SetFloat( "leftValue", flDefault );
		c->SetFloat( "rightValue", flDefault );
		pRight->SetFloat( pszAttr, flDefault );
		DmxElement *r = FindOrCreateChannel( nShot, pRight, pszAttr, DMX_FLOAT, pSet->name );
		r->SetElem( "fromElement", c );
		l->SetStr( "fromAttribute", "leftValue" );
		r->SetStr( "fromAttribute", "rightValue" );
		c->SetElem( "leftvaluechannel", l );
		c->SetElem( "rightvaluechannel", r );
	}
	else
	{
		l->SetStr( "fromAttribute", "value" );
		c->SetElem( "channel", l );
	}
	Append( pSet, "controls", c );
	Append( pGroup, "controls", c );
}

// Sliders always go from 0 to 1. SFM turns that into real units with an expression.
static DmxElement *CreateConnection( DmxDocument &doc, const std::string &name, DmxElement *pFrom, const char *pszFrom, DmxElement *pTo, const char *pszTo )
{
	DmxElement *conn = doc.Create( "DmeConnectionOperator", name );
	DmxElement *in = doc.Create( "DmeAttributeReference", "" ), *out = doc.Create( "DmeAttributeReference", "" );
	in->SetElem( "element", pFrom );
	in->SetStr( "attributeName", pszFrom );
	in->SetInt( "attributeIndex", 0 );
	out->SetElem( "element", pTo );
	out->SetStr( "attributeName", pszTo );
	out->SetInt( "attributeIndex", 0 );
	conn->SetElem( "input", in );
	conn->Append( "outputs", out );
	return conn;
}

void Session::AddScaledControl( int nShot, DmxElement *pGroup, DmxElement *pSet, const std::string &name, DmxElement *pTarget,
	const char *pszAttr, float flLow, float flHigh )
{
	float flNow = ( pTarget->Float( pszAttr ) - flLow ) / ( flHigh - flLow );
	flNow = std::min( std::max( flNow, 0.0f ), 1.0f );

	DmxElement *expr = doc.Create( "DmeExpressionOperator", name + "_rescale" );
	expr->SetFloat( "result", pTarget->Float( pszAttr ) );
	expr->SetStr( "expr", "lerp(value, lo, hi)" );
	expr->SetBool( "spewresult", false );
	expr->SetFloat( "value", flNow );
	expr->SetFloat( "lo", flLow );
	expr->SetFloat( "hi", flHigh );

	pSet->Append( "operators", expr );
	pSet->Append( "operators", CreateConnection( doc, name + "_connection", expr, "result", pTarget, pszAttr ) );
	AddValueControl( nShot, pGroup, pSet, name, flNow, expr, "value", NULL );
}

DmxElement *Session::ControlChannel( int nShot, const Control &c, int nPart ) const
{
	const char *pszAttr = c.isTransform ? ( nPart ? "orientationChannel" : "positionChannel" )
		: ( c.stereo ? ( nPart ? "rightvaluechannel" : "leftvaluechannel" ) : "channel" );
	DmxElement *ch = c.element->Elem( pszAttr );
	if ( ch || nShot < 0 || nShot >= (int)m_shots.size() )
		return ch;

	// Older sessions don't link back from the control, look for the channel it feeds
	const char *pszFrom = c.isTransform ? ( nPart ? "valueOrientation" : "valuePosition" )
		: ( c.stereo ? ( nPart ? "rightValue" : "leftValue" ) : "value" );
	ClipOf( nShot, NULL );
	for ( std::map<const DmxElement *, DmxElement *>::const_iterator it = m_clips.begin(); it != m_clips.end(); ++it )
	{
		if ( it->first->Elem( "fromElement" ) == c.element && it->first->Str( "fromAttribute" ) == pszFrom )
			return const_cast<DmxElement *>( it->first );
	}
	return NULL;
}

static ControlGroup ReadGroup( const DmxElement *g, std::set<const DmxElement *> &seen, int nDepth )
{
	ControlGroup out;
	out.name = g->name;
	out.element = const_cast<DmxElement *>( g );
	out.visible = g->Bool( "visible", true );
	if ( nDepth > 32 )
		return out;
	const std::vector<DmxElement *> &controls = g->Elems( "controls" );
	for ( size_t i = 0; i < controls.size(); ++i )
	{
		DmxElement *e = controls[i];
		if ( !e || !seen.insert( e ).second )
			continue;
		Control c;
		c.element = e;
		c.name = e->name;
		c.isTransform = e->type == "DmeTransformControl" || e->Find( "valuePosition" );
		c.stereo = !c.isTransform && ( e->Find( "leftvaluechannel" ) || e->Find( "leftValue" ) );
		out.controls.push_back( c );
	}
	const std::vector<DmxElement *> &children = g->Elems( "children" );
	for ( size_t i = 0; i < children.size(); ++i )
	{
		if ( children[i] && seen.insert( children[i] ).second )
			out.children.push_back( ReadGroup( children[i], seen, nDepth + 1 ) );
	}
	return out;
}

std::vector<AnimSet> Session::AnimSets( int nShot ) const
{
	std::vector<AnimSet> out;
	if ( nShot < 0 || nShot >= (int)m_shots.size() )
		return out;
	const std::vector<DmxElement *> &sets = m_shots[ nShot ].clip->Elems( "animationSets" );
	for ( size_t i = 0; i < sets.size(); ++i )
	{
		if ( !sets[i] )
			continue;
		AnimSet a;
		a.root.element = NULL;
		a.root.visible = true;
		a.element = sets[i];
		a.name = sets[i]->name;
		static const char *targets[] = { "gameModel", "camera", "light", "particleSystem" };
		a.target = NULL;
		for ( int t = 0; t < 4 && !a.target; ++t )
			a.target = sets[i]->Elem( targets[t] );
		std::set<const DmxElement *> seen;
		const DmxElement *root = sets[i]->Elem( "rootControlGroup" );
		if ( root )
			a.root = ReadGroup( root, seen, 0 );
		// whatever isn't in a group
		DmxElement loose;
		loose.name = "Other";
		loose.Array( "controls", DMX_ELEMENT )->elems = sets[i]->Elems( "controls" );
		ControlGroup rest = ReadGroup( &loose, seen, 0 );
		rest.element = NULL;
		if ( !rest.controls.empty() )
		{
			if ( root )
				a.root.children.push_back( rest );
			else
				a.root.controls = rest.controls;
		}
		out.push_back( a );
	}
	return out;
}

static DmxElement *ChildGroup( DmxDocument &doc, DmxElement *pParent, const std::string &name )
{
	const std::vector<DmxElement *> &children = pParent->Elems( "children" );
	for ( size_t i = 0; i < children.size(); ++i )
	{
		if ( children[i]->name == name )
			return children[i];
	}
	DmxElement *g = CreateControlGroup( doc, name );
	pParent->Append( "children", g );
	return g;
}

std::string Lower( std::string s )
{
	for ( size_t i = 0; i < s.size(); ++i )
		s[i] = s[i] >= 'A' && s[i] <= 'Z' ? s[i] + 32 : s[i];
	return s;
}

// Sorts the usual biped bones into the groups animators expect; other skeletons end up in "Bones"
// The groups SFM sorts bones into. Rig scripts hide and move them by these names.
static DmxElement *BoneGroup( DmxDocument &doc, DmxElement *pRoot, const std::string &boneName )
{
	std::string s = Lower( boneName );
	bool bLeft = s.size() > 2 && ( s.compare( s.size() - 2, 2, "_l" ) == 0 || s.find( "_l_" ) != std::string::npos || s.find( " l " ) != std::string::npos );
	static const struct { const char *part, *group; } parts[] =
	{
		{ "thumb", "Fingers" }, { "index", "Fingers" }, { "middle", "Fingers" }, { "ring", "Fingers" }, { "pinky", "Fingers" }, { "finger", "Fingers" },
		{ "collar", "Arms" }, { "clavicle", "Arms" }, { "upperarm", "Arms" }, { "lowerarm", "Arms" }, { "forearm", "Arms" }, { "hand", "Arms" },
		{ "hip_", "Legs" }, { "thigh", "Legs" }, { "knee", "Legs" }, { "calf", "Legs" }, { "foot", "Legs" }, { "toe", "Legs" },
		{ "pelvis", "Body" }, { "spine", "Body" }, { "neck", "Body" }, { "head", "Body" }, { "root", "Body" },
	};
	for ( size_t i = 0; i < sizeof( parts ) / sizeof( parts[0] ); ++i )
	{
		if ( s.find( parts[i].part ) == std::string::npos )
			continue;
		DmxElement *g = ChildGroup( doc, pRoot, parts[i].group );
		return i < 6 ? ChildGroup( doc, g, bLeft ? "LeftFingers" : "RightFingers" ) : g;
	}
	return ChildGroup( doc, pRoot, "Other" );
}

static std::string FileName( std::string name )
{
	size_t slash = name.find_last_of( "/\\" );
	if ( slash != std::string::npos )
		name = name.substr( slash + 1 );
	if ( name.size() > 4 && name.compare( name.size() - 4, 4, ".mdl" ) == 0 )
		name.resize( name.size() - 4 );
	return name;
}

static std::string UniqueName( const DmxElement *pShot, const std::string &name )
{
	const std::vector<DmxElement *> &sets = pShot->Elems( "animationSets" );
	// camera1 is followed by camera2, heavy by heavy2
	size_t nDigits = name.size();
	while ( nDigits > 1 && name[ nDigits - 1 ] >= '0' && name[ nDigits - 1 ] <= '9' && name.size() - nDigits < 6 )
		--nDigits;
	bool bNumbered = nDigits < name.size();
	std::string base = name.substr( 0, nDigits );
	int nFirst = bNumbered ? atoi( name.c_str() + nDigits ) : 1;
	for ( int n = nFirst; ; ++n )
	{
		char sz[16];
		snprintf( sz, sizeof( sz ), "%d", n );
		std::string s = n == nFirst ? name : base + sz;
		bool bUsed = false;
		for ( size_t i = 0; i < sets.size() && !bUsed; ++i )
			bUsed = sets[i] && sets[i]->name == s;
		if ( !bUsed )
			return s;
	}
}

static DmxElement *SceneGroup( DmxDocument &doc, DmxElement *pShot, const char *pszName, DmxElement *&pNew )
{
	pNew = NULL;
	DmxElement *scene = pShot->Elem( "scene" );
	const std::vector<DmxElement *> &children = scene->Elems( "children" );
	for ( size_t i = 0; i < children.size(); ++i )
	{
		if ( children[i] && children[i]->name == pszName )
			return children[i];
	}
	return pNew = CreateDag( doc, "DmeDag", pszName, Transform() );
}

void Session::PlaceInScene( int nShot, const char *pszGroup, DmxElement *pObject )
{
	DmxElement *pShot = m_shots[ nShot ].clip, *pNewGroup;
	if ( !pShot->Elem( "scene" ) )
	{
		Touch( pShot->Get( "scene", DMX_ELEMENT ) );
		pShot->SetElem( "scene", CreateDag( doc, "DmeDag", "scene", Transform() ) );
	}
	DmxElement *pGroup = SceneGroup( doc, pShot, pszGroup, pNewGroup );
	if ( pNewGroup )
		Append( pShot->Elem( "scene" ), "children", pNewGroup );
	Append( pGroup, "children", pObject );
}

DmxElement *Session::AddModel( int nShot, const std::string &modelName, const std::vector<BoneState> &bones, const std::vector<FlexInfo> &flexes )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() )
		return NULL;
	BeginUndo( "Add model" );
	std::string name = UniqueName( m_shots[ nShot ].clip, FileName( modelName ) );
	DmxElement *m = CreateDag( doc, "DmeGameModel", name, Transform() );
	m->SetStr( "modelName", modelName );
	m->SetInt( "skin", 0 );
	m->SetInt( "body", 0 );
	m->SetInt( "sequence", 0 );
	m->SetInt( "flags", 0 );
	m->SetBool( "evaluateProceduralBones", false );
	m->Array( "flexWeights", DMX_FLOAT );
	m->Array( "globalFlexControllers", DMX_ELEMENT );
	m->Array( "bones", DMX_ELEMENT );
	PlaceInScene( nShot, "Models", m );

	DmxElement *set = CreateAnimSet( nShot, name, "gameModel", m );
	DmxElement *root = set->Elem( "rootControlGroup" );

	// Faces first, like SFM. left_x and right_x are one slider.
	std::map<std::string, DmxElement *> ops;
	for ( size_t i = 0; i < flexes.size(); ++i )
	{
		DmxElement *op = doc.Create( "DmeGlobalFlexControllerOperator", flexes[i].name );
		op->SetFloat( "flexWeight", flexes[i].restValue );
		op->SetElem( "gameModel", m );
		m->Append( "globalFlexControllers", op );
		ops[ flexes[i].name ] = op;
	}
	// Many models give every slider a group of its own, which is no help to anyone
	std::map<std::string, int> groupSizes;
	for ( size_t i = 0; i < flexes.size(); ++i )
		++groupSizes[ flexes[i].group ];
	for ( size_t i = 0; i < flexes.size(); ++i )
	{
		const FlexInfo &f = flexes[i];
		std::string group = f.group.empty() || f.group == "0" || groupSizes[ f.group ] < 3 ? "Face" : f.group;
		if ( f.name.compare( 0, 5, "left_" ) == 0 && ops.count( "right_" + f.name.substr( 5 ) ) )
			AddValueControl( nShot, ChildGroup( doc, root, group ), set, f.name.substr( 5 ), f.restValue, ops[ f.name ], "flexWeight", ops[ "right_" + f.name.substr( 5 ) ] );
		else if ( f.name.compare( 0, 6, "right_" ) == 0 && ops.count( "left_" + f.name.substr( 6 ) ) )
			continue;
		else
			AddValueControl( nShot, ChildGroup( doc, root, group ), set, f.name, f.restValue, ops[ f.name ], "flexWeight", NULL );
	}

	AddTransformControl( nShot, ChildGroup( doc, root, "Root" ), set, "rootTransform", m->Elem( "transform" ) );
	for ( size_t i = 0; i < bones.size(); ++i )
	{
		char sz[300];
		snprintf( sz, sizeof( sz ), "bone %d (%s)", (int)i, bones[i].name.c_str() );
		DmxElement *t = CreateTransform( doc, sz, bones[i].local );
		m->Append( "bones", t );
		AddTransformControl( nShot, BoneGroup( doc, root, bones[i].name ), set, bones[i].name, t );
	}

	// The same transforms once more as a tree, which is how rigs find the bones
	std::vector<DmxElement *> dags( bones.size() );
	for ( size_t i = 0; i < bones.size(); ++i )
	{
		dags[i] = CreateDag( doc, "DmeDag", bones[i].name, Transform() );
		dags[i]->SetElem( "transform", m->Elems( "bones" )[i] );
	}
	for ( size_t i = 0; i < bones.size(); ++i )
	{
		int nParent = bones[i].parent;
		( nParent >= 0 && nParent < (int)i ? dags[ nParent ] : m )->Append( "children", dags[i] );
	}
	Attach();
	EndUndo();
	return m;
}

void Session::AddLightControls( int nShot, DmxElement *set, DmxElement *l )
{
	DmxElement *root = ChildGroup( doc, set->Elem( "rootControlGroup" ), "all" );
	static const struct { const char *name; float lo, hi; } sliders[] =
	{
		{ "intensity", 0.0f, 5000.0f }, { "horizontalFOV", 1.0f, 150.0f }, { "verticalFOV", 1.0f, 150.0f }, { "minDistance", 1.0f, 500.0f },
		{ "maxDistance", 1.0f, 5000.0f }, { "quadraticAttenuation", 0.0f, 10000.0f }, { "shadowFilterSize", 0.0f, 20.0f },
	};
	for ( size_t i = 0; i < sizeof( sliders ) / sizeof( sliders[0] ); ++i )
		AddScaledControl( nShot, root, set, sliders[i].name, l, sliders[i].name, sliders[i].lo, sliders[i].hi );

	// Three sliders make the color
	DmxElement *pack = doc.Create( "DmePackColorOperator", "color_pack" );
	const DmxAttr *now = l->Find( "color" );
	int rgb[3] = { 255, 255, 255 };
	for ( int i = 0; i < 3 && now && now->type == DMX_COLOR; ++i )
		rgb[i] = now->ints[i];
	pack->SetColor( "color", rgb[0], rgb[1], rgb[2], 255 );
	pack->SetFloat( "alpha", 1.0f );
	set->Append( "operators", pack );
	static const char *channels[] = { "red", "green", "blue" };
	for ( int i = 0; i < 3; ++i )
		AddValueControl( nShot, root, set, std::string( "color_" ) + channels[i], rgb[i] / 255.0f, pack, channels[i], NULL );
	set->Append( "operators", CreateConnection( doc, "color_connection", pack, "color", l, "color" ) );
	AddTransformControl( nShot, root, set, "transform", l->Elem( "transform" ) );
}

DmxElement *Session::AddLight( int nShot, const std::string &baseName )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() )
		return NULL;
	BeginUndo( "Add light" );
	std::string name = UniqueName( m_shots[ nShot ].clip, baseName );
	DmxElement *l = CreateDag( doc, "DmeProjectedLight", name, Transform() );
	l->SetColor( "color", 255, 255, 255, 255 );
	l->SetFloat( "intensity", 1000.0f );
	l->SetFloat( "constantAttenuation", 0.0f );
	l->SetFloat( "linearAttenuation", 0.0f );
	l->SetFloat( "quadraticAttenuation", 1500.0f );
	l->SetFloat( "minDistance", 10.0f );
	l->SetFloat( "maxDistance", 1000.0f );
	l->SetFloat( "horizontalFOV", 45.0f );
	l->SetFloat( "verticalFOV", 45.0f );
	l->SetBool( "castsShadows", true );
	l->SetFloat( "shadowDepthBias", 0.0005f );
	l->SetFloat( "shadowSlopeScaleDepthBias", 2.0f );
	l->SetFloat( "shadowFilterSize", 3.0f );
	l->SetFloat( "shadowAtten", 0.0f );
	l->SetStr( "texture", "effects/flashlight001" );
	PlaceInScene( nShot, "Lights", l );

	AddLightControls( nShot, CreateAnimSet( nShot, name, "light", l ), l );
	Attach();
	EndUndo();
	return l;
}

DmxElement *Session::AddCamera( int nShot, const std::string &baseName )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() )
		return NULL;
	BeginUndo( "Add camera" );
	std::string name = UniqueName( m_shots[ nShot ].clip, baseName );
	DmxElement *c = CreateDag( doc, "DmeCamera", name, Transform() );
	c->SetFloat( "fieldOfView", 60.0f );
	c->SetFloat( "zNear", 3.0f );
	c->SetFloat( "zFar", 28400.0f );
	c->SetFloat( "focalDistance", 72.0f );
	c->SetFloat( "aperture", 0.2f );
	c->SetFloat( "shutterSpeed", 1.0f / 48.0f );
	c->SetFloat( "toneMapScale", 1.0f );
	c->SetFloat( "bloomScale", 0.28f );
	c->SetFloat( "SSAOBias", 0.0005f );
	c->SetFloat( "SSAOStrength", 1.0f );
	c->SetFloat( "SSAORadius", 15.0f );
	PlaceInScene( nShot, "Cameras", c );

	DmxElement *set = CreateAnimSet( nShot, name, "camera", c );
	DmxElement *root = ChildGroup( doc, set->Elem( "rootControlGroup" ), "all" );
	AddScaledControl( nShot, root, set, "fieldOfView", c, "fieldOfView", 5.0f, 110.0f );
	AddScaledControl( nShot, root, set, "focalDistance", c, "focalDistance", 1.0f, 1000.0f );
	AddScaledControl( nShot, root, set, "aperture", c, "aperture", 0.0f, 10.0f );
	AddScaledControl( nShot, root, set, "toneMapScale", c, "toneMapScale", 0.0f, 4.0f );
	AddScaledControl( nShot, root, set, "bloomScale", c, "bloomScale", 0.0f, 4.0f );
	AddScaledControl( nShot, root, set, "SSAOBias", c, "SSAOBias", 0.0f, 0.005f );
	AddScaledControl( nShot, root, set, "SSAOStrength", c, "SSAOStrength", 0.0f, 10.0f );
	AddScaledControl( nShot, root, set, "SSAORadius", c, "SSAORadius", 0.0f, 60.0f );
	AddTransformControl( nShot, root, set, "transform", c->Elem( "transform" ) );
	Attach();
	EndUndo();
	return c;
}

std::vector<DmxElement *> Session::Cameras( int nShot ) const
{
	std::vector<DmxElement *> out;
	std::vector<AnimSet> sets = AnimSets( nShot );
	for ( size_t i = 0; i < sets.size(); ++i )
	{
		if ( IsType( sets[i].target, "DmeCamera" ) )
			out.push_back( sets[i].target );
	}
	DmxElement *cam = nShot >= 0 && nShot < (int)m_shots.size() ? m_shots[ nShot ].clip->Elem( "camera" ) : NULL;
	if ( cam && std::find( out.begin(), out.end(), cam ) == out.end() )
		out.insert( out.begin(), cam );
	return out;
}

bool Session::SetShotCamera( int nShot, DmxElement *pCamera )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() || !pCamera )
		return false;
	BeginUndo( "Set shot camera" );
	Touch( m_shots[ nShot ].clip->Get( "camera", DMX_ELEMENT ) );
	m_shots[ nShot ].clip->SetElem( "camera", pCamera );
	EndUndo();
	return true;
}

void RemoveFromTree( Session &s, DmxElement *pDag, const DmxElement *e, int nDepth )
{
	DmxAttr *children = pDag ? pDag->Find( "children" ) : NULL;
	if ( !children || nDepth > 256 )
		return;
	if ( std::find( children->elems.begin(), children->elems.end(), e ) != children->elems.end() )
	{
		s.Touch( children );
		Erase( children->elems, e );
	}
	for ( size_t i = 0; i < children->elems.size(); ++i )
		RemoveFromTree( s, children->elems[i], e, nDepth + 1 );
}

bool Session::RemoveAnimSet( int nShot, DmxElement *pSet )
{
	if ( nShot < 0 || nShot >= (int)m_shots.size() || !pSet )
		return false;
	DmxElement *pShot = m_shots[ nShot ].clip;
	DmxAttr *sets = pShot->Find( "animationSets" );
	if ( !sets || std::find( sets->elems.begin(), sets->elems.end(), pSet ) == sets->elems.end() )
		return false;
	std::vector<AnimSet> all = AnimSets( nShot );
	DmxElement *target = NULL;
	for ( size_t i = 0; i < all.size(); ++i )
	{
		if ( all[i].element == pSet )
			target = all[i].target;
	}
	if ( target && target == pShot->Elem( "camera" ) )
		return false;		// the shot would have nothing to look through

	BeginUndo( "Delete" );
	Touch( sets );
	Erase( sets->elems, pSet );
	if ( target )
		RemoveFromTree( *this, pShot->Elem( "scene" ), target, 0 );

	// and the animation that belonged to it
	std::set<const DmxElement *> controls;
	const std::vector<DmxElement *> &list = pSet->Elems( "controls" );
	controls.insert( list.begin(), list.end() );
	ClipOf( nShot, NULL );
	std::map<const DmxElement *, DmxElement *> clips = m_clips;
	for ( std::map<const DmxElement *, DmxElement *>::iterator it = clips.begin(); it != clips.end(); ++it )
	{
		if ( it->first->Elem( "fromElement" ) && controls.count( it->first->Elem( "fromElement" ) ) )
		{
			DmxAttr *channels = it->second->Find( "channels" );
			Touch( channels );
			Erase( channels->elems, it->first );
		}
	}
	Attach();
	EndUndo();
	return true;
}

} // namespace sfm
