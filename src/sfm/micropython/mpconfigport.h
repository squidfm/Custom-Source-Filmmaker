// MicroPython settings for rig scripts, see README.md in this folder
#include <stdint.h>
#ifdef _MSC_VER
#include <malloc.h>
#include <stdio.h>
#include <sys/types.h>
#else
#include <alloca.h>
#endif

typedef intptr_t mp_int_t;
typedef uintptr_t mp_uint_t;
typedef long mp_off_t;

#define MICROPY_CONFIG_ROM_LEVEL				( MICROPY_CONFIG_ROM_LEVEL_CORE_FEATURES )
#define MICROPY_ENABLE_COMPILER					( 1 )
#define MICROPY_ENABLE_GC						( 1 )
#define MICROPY_ENABLE_SOURCE_LINE				( 1 )
#define MICROPY_ERROR_REPORTING					( MICROPY_ERROR_REPORTING_DETAILED )
#define MICROPY_STACK_CHECK						( 1 )
#define MICROPY_KBD_EXCEPTION					( 1 )
#define MICROPY_ENABLE_EXTERNAL_IMPORT			( 0 )
#define MICROPY_LONGINT_IMPL					( MICROPY_LONGINT_IMPL_MPZ )
#define MICROPY_FLOAT_IMPL						( MICROPY_FLOAT_IMPL_DOUBLE )
#define MICROPY_USE_INTERNAL_PRINTF				( 0 )
#define MICROPY_NLR_SETJMP						( 1 )
#define MICROPY_GCREGS_SETJMP					( 1 )
#define MICROPY_ENABLE_DYNRUNTIME				( 0 )

#define MICROPY_CAN_OVERRIDE_BUILTINS			( 1 )
#define MICROPY_PY_FUNCTION_ATTRS				( 1 )
#define MICROPY_PY_DESCRIPTORS					( 1 )
#define MICROPY_PY_DELATTR_SETATTR				( 1 )
#define MICROPY_PY_ALL_SPECIAL_METHODS			( 1 )
#define MICROPY_PY_REVERSE_SPECIAL_METHODS		( 1 )
#define MICROPY_PY_BUILTINS_COMPILE				( 1 )
#define MICROPY_PY_BUILTINS_STR_UNICODE			( 0 )
#define MICROPY_PY_BUILTINS_STR_CENTER			( 1 )
#define MICROPY_PY_BUILTINS_STR_PARTITION		( 1 )
#define MICROPY_PY_BUILTINS_STR_SPLITLINES		( 1 )
#define MICROPY_PY_BUILTINS_FROZENSET			( 1 )
#define MICROPY_PY_BUILTINS_NOTIMPLEMENTED		( 1 )
#define MICROPY_PY_BUILTINS_ROUND_INT			( 1 )
#define MICROPY_PY_COLLECTIONS_ORDEREDDICT		( 1 )
#define MICROPY_PY_MATH_CONSTANTS				( 1 )
#define MICROPY_SFM_PYTHON2_DICTS				( 1 )
#define MICROPY_PY_IO							( 0 )
#define MICROPY_PY_SYS_PLATFORM					"win32"
#define MICROPY_PY_SYS_EXC_INFO					( 1 )
#define MICROPY_PY_MICROPYTHON					( 0 )

// Lets a script that never ends be stopped
extern void sfm_script_tick( void );
#define MICROPY_VM_HOOK_COUNT					( 1000 )
#define MICROPY_VM_HOOK_INIT					static unsigned int vm_hook_divisor = MICROPY_VM_HOOK_COUNT;
#define MICROPY_VM_HOOK_POLL					if ( --vm_hook_divisor == 0 ) { vm_hook_divisor = MICROPY_VM_HOOK_COUNT; sfm_script_tick(); }
#define MICROPY_VM_HOOK_LOOP					MICROPY_VM_HOOK_POLL
#define MICROPY_VM_HOOK_RETURN					MICROPY_VM_HOOK_POLL

#define MICROPY_MPHALPORT_H						"port/mphalport.h"

#ifdef _MSC_VER
#pragma warning( disable : 4018 4090 4100 4127 4146 4200 4204 4210 4221 4244 4245 4267 4295 4310 4334 4389 4456 4457 4459 4505 4611 4701 4702 4703 4706 4996 )
#define MP_ENDIANNESS_LITTLE					( 1 )
#define NORETURN								__declspec( noreturn )
#define MP_WEAK
#define MP_NOINLINE								__declspec( noinline )
#define MP_ALWAYSINLINE							__forceinline
#define MP_LIKELY( x )							( x )
#define MP_UNLIKELY( x )						( x )
#define MP_SSIZE_MAX							_I64_MAX
#define SSIZE_MAX								_I64_MAX
#define restrict								__restrict
#ifndef __cplusplus
#define alignof( t )							__alignof( t )
#endif
typedef __int64 ssize_t;
#endif
