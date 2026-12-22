//========= Custom Source Filmmaker ============//
//
// Purpose: The bridge between MicroPython and the rest, see sfm_script.h
//
//==============================================//
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "py/builtin.h"
#include "py/compile.h"
#include "py/gc.h"
#include "py/objmodule.h"
#include "py/runtime.h"
#include "py/stackctrl.h"
#include "shared/runtime/gchelper.h"
#include "port/sfm_script.h"

static struct
{
	sfm_host_call_t		call;
	sfm_host_print_t	print;
	void				*user;
	clock_t				end;
	jmp_buf				*fatal;
} s_host;

#define MAX_ARGS	16

static mp_obj_t host_call( size_t n_args, const mp_obj_t *args )
{
	sfm_value_t v[ MAX_ARGS ], r;
	const char *name = mp_obj_str_get_str( args[0] ), *error;
	size_t i, k;
	if ( n_args - 1 > MAX_ARGS )
		mp_raise_ValueError( MP_ERROR_TEXT( "too many arguments" ) );
	memset( v, 0, sizeof( v ) );
	memset( &r, 0, sizeof( r ) );
	r.type = 'n';
	for ( i = 1; i < n_args; ++i )
	{
		sfm_value_t *p = &v[ i - 1 ];
		mp_obj_t o = args[i];
		if ( o == mp_const_none )
			p->type = 'n';
		else if ( mp_obj_is_bool( o ) )
		{
			p->type = 'b';
			p->i = mp_obj_is_true( o );
			p->f = (double)p->i;
		}
		else if ( mp_obj_is_int( o ) )
		{
			p->type = 'i';
			p->i = mp_obj_get_int_truncated( o );
			p->f = mp_obj_get_float( o );
		}
		else if ( mp_obj_is_float( o ) )
		{
			p->type = 'f';
			p->f = mp_obj_get_float( o );
			p->i = p->f > -9e18 && p->f < 9e18 ? (long long)p->f : 0;
		}
		else if ( mp_obj_is_str( o ) )
		{
			p->type = 's';
			p->s = mp_obj_str_get_data( o, &p->count );
		}
		else
		{
			mp_obj_t *items;
			double *d;
			mp_obj_get_array( o, &p->count, &items );		// raises TypeError if it is something else
			d = m_new( double, p->count + 1 );
			for ( k = 0; k < p->count; ++k )
				d[k] = mp_obj_get_float( items[k] );
			p->type = 'v';
			p->v = d;
		}
	}
	error = s_host.call( s_host.user, name, v, (int)n_args - 1, &r );
	if ( error )
		mp_raise_msg_varg( &mp_type_RuntimeError, MP_ERROR_TEXT( "%s" ), error );
	switch ( r.type )
	{
	case 'b': return mp_obj_new_bool( r.i != 0 );
	case 'i': return mp_obj_new_int_from_ll( r.i );
	case 'f': return mp_obj_new_float( r.f );
	case 's': return mp_obj_new_str( r.s, r.count );
	case 'v':
	case 'l':
		{
			mp_obj_t list = mp_obj_new_list( 0, NULL );
			for ( k = 0; k < r.count; ++k )
				mp_obj_list_append( list, r.type == 'v' ? mp_obj_new_float( r.v[k] ) : mp_obj_new_int_from_ll( (long long)r.v[k] ) );
			return list;
		}
	}
	return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN( host_call_obj, 1, MAX_ARGS + 1, host_call );

// An empty module that can be imported afterwards
static mp_obj_t host_module( mp_obj_t name )
{
	return mp_obj_new_module( mp_obj_str_get_qstr( name ) );
}
static MP_DEFINE_CONST_FUN_OBJ_1( host_module_obj, host_module );

static const mp_rom_map_elem_t host_globals_table[] =
{
	{ MP_ROM_QSTR( MP_QSTR___name__ ), MP_ROM_QSTR( MP_QSTR__host ) },
	{ MP_ROM_QSTR( MP_QSTR_call ), MP_ROM_PTR( &host_call_obj ) },
	{ MP_ROM_QSTR( MP_QSTR_module ), MP_ROM_PTR( &host_module_obj ) },
};
static MP_DEFINE_CONST_DICT( host_globals, host_globals_table );

const mp_obj_module_t sfm_host_module =
{
	.base = { &mp_type_module },
	.globals = (mp_obj_dict_t *)&host_globals,
};
MP_REGISTER_MODULE(MP_QSTR__host, sfm_host_module);

void mp_hal_stdout_tx_strn_cooked( const char *str, size_t len )
{
	if ( s_host.print )
		s_host.print( s_host.user, str, len );
}

void sfm_script_tick( void )
{
	if ( s_host.end && clock() > s_host.end )
	{
		s_host.end = 0;		// once: gives "finally" a chance
		mp_sched_keyboard_interrupt();
	}
}

void gc_collect( void )
{
	gc_collect_start();
	gc_helper_collect_regs_and_stack();
	gc_collect_end();
}

// Only when an exception has nowhere to go, such as running out of memory while starting
void nlr_jump_fail( void *val )
{
	(void)val;
	if ( s_host.fatal )
		longjmp( *s_host.fatal, 1 );
	abort();
}

int sfm_script_run( const sfm_script_source_t *sources, int count, sfm_host_call_t call, sfm_host_print_t print, void *user, double max_seconds )
{
	const size_t nHeap = 64 * 1024 * 1024;
	volatile int ok = 0;
	void *heap = malloc( nHeap );
	jmp_buf fatal;
	nlr_buf_t nlr;
	int i;
	if ( !heap )
		return 0;
	s_host.call = call;
	s_host.print = print;
	s_host.user = user;
	s_host.end = clock() + (clock_t)( max_seconds * CLOCKS_PER_SEC );
	s_host.fatal = &fatal;
	if ( setjmp( fatal ) == 0 )
	{
		mp_stack_ctrl_init();
		mp_stack_set_limit( 256 * 1024 );
		gc_init( heap, (char *)heap + nHeap );
		mp_init();
		if ( nlr_push( &nlr ) == 0 )
		{
			for ( i = 0; i < count; ++i )
			{
				mp_lexer_t *lex = mp_lexer_new_from_str_len( qstr_from_str( sources[i].name ), sources[i].text, sources[i].len, 0 );
				qstr name = lex->source_name;
				mp_parse_tree_t tree = mp_parse( lex, MP_PARSE_FILE_INPUT );
				mp_obj_dict_t *before = mp_globals_get();
				mp_obj_t run;
				if ( i < count - 1 )
				{
					// Out of the reach of whatever the last one defines
					mp_obj_dict_t *own = mp_obj_module_get_globals( mp_obj_new_module( name ) );
					mp_globals_set( own );
					mp_locals_set( own );
				}
				run = mp_compile( &tree, name, false );
				mp_call_function_0( run );
				mp_globals_set( before );
				mp_locals_set( before );
			}
			nlr_pop();
			ok = 1;
		}
		else
			mp_obj_print_exception( &mp_plat_print, MP_OBJ_FROM_PTR( nlr.ret_val ) );
		mp_deinit();
	}
	else if ( print )
		print( user, "The script ran out of memory\n", 29 );
	s_host.fatal = NULL;
	free( heap );
	return ok;
}
