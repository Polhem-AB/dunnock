/* Prints the ABI version and the build information of the installed library. */
#include <stdio.h>

#include "dunnock.h"

int main(void) {
  if (dunnock_abi_version() != DUNNOCK_ABI_VERSION) return 1;
  printf("ABI %d %s\n", (int)dunnock_abi_version(), dunnock_build_info());
  return 0;
}
