// So that nothing needs extmod/virtpin.h
#define mp_hal_pin_obj_t
#include "py/mpconfig.h"
void mp_hal_stdout_tx_strn_cooked( const char *str, size_t len );
