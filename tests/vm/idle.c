/* Test-only idle tuner. No device I/O or channels. */
#include <stdint.h>
int OpenMtalDeviceHandle(void){return 0;}
int _DRV_GetMtalDeviceHandle(void){return 0;}
int MTDMX_GetPid(uint8_t n,uint32_t flags,void* result){return -1;}
int MTDMX_SetDVBKey(void){__builtin_trap();}
int MTDMX_SetDescramblPid(void){__builtin_trap();}
