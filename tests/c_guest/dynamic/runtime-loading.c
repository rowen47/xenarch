#include <dlfcn.h>
#include <stdio.h>

int main(void)
{
    if (dlopen("/lib/libxenarch-missing.so", RTLD_NOW) || !dlerror()) return 1;
    puts("before dlopen");
    void *library = dlopen("libchain.so", RTLD_NOW | RTLD_LOCAL);
    if (!library) {
        fputs(dlerror(), stderr);
        return 2;
    }
    int (*value)(void) = (int (*)(void))dlsym(library, "dynamic_value");
    int *global = dlsym(library, "dynamic_global");
    if (!value || !global || value() != 17 || *global != 8) return 3;
    if (dlsym(library, "xenarch_missing_symbol") || !dlerror()) return 4;
    *global = 20;
    if (dlclose(library)) return 5;
    puts("after dlclose");

    library = dlopen("libchain.so", RTLD_NOW | RTLD_LOCAL);
    if (!library) return 6;
    value = (int (*)(void))dlsym(library, "dynamic_value");
    if (!value || value() != 29 || dlclose(library)) return 7;
    puts("runtime loading: ok");
    return 0;
}
