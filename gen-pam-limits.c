#include "native/auth-limits.h"
#include <stdio.h>

int main(void) {
#ifdef AERIAL_AUTH_MAX_RESP_SIZE_OVERRIDE
    const char *source = "build-override";
#else
    const char *source = "c-header";
#endif
    printf("{ \"maxResponseSize\": %d, \"source\": \"%s\" }\n",
           (int)AERIAL_AUTH_MAX_RESP_SIZE, source);
    return 0;
}
