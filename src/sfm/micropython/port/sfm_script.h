//========= Custom Source Filmmaker ============//
//
// Purpose: Runs Python scripts. Everything they can do outside of the language goes
//          through one function of the program.
//
//==============================================//
#ifndef SFM_SCRIPT_H
#define SFM_SCRIPT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sfm_value_s
{
	char		type;		// n none, b bool, i int, f float, s string, v list of floats, l list of ints
	long long	i;
	double		f;
	const char	*s;			// strings and lists belong to the side that made them, and last until the next call
	size_t		count;		// length of the string or list
	const double *v;
} sfm_value_t;

// Returns an error message, NULL if all went well. Must not throw.
typedef const char *( *sfm_host_call_t )( void *user, const char *name, const sfm_value_t *args, int count, sfm_value_t *result );
typedef void ( *sfm_host_print_t )( void *user, const char *text, size_t len );

typedef struct sfm_script_source_s
{
	const char	*name;		// shown in error messages
	const char	*text;
	size_t		len;
} sfm_script_source_t;

// Runs the sources one after the other, the last one as __main__ and the others as modules of
// their own. Returns 1 if all of them ran to
// their end. If not, the error has been printed.
int sfm_script_run( const sfm_script_source_t *sources, int count, sfm_host_call_t call, sfm_host_print_t print, void *user, double max_seconds );

#ifdef __cplusplus
}
#endif

#endif
