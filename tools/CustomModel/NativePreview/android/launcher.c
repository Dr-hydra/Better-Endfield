#include <mono/jit/jit.h>
#include <mono/metadata/appdomain.h>
#include <mono/metadata/assembly.h>
#include <mono/metadata/mono-config.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char** argv) {
    if (argc < 2) {
        fprintf(stderr, "usage: %s <assembly> [args...]\n", argv[0]);
        return 2;
    }
    const char* assemblies = getenv("MONO_PATH");
    if (assemblies && *assemblies) mono_set_assemblies_path(assemblies);
    mono_config_parse(NULL);
    MonoDomain* domain = mono_jit_init("BetterEndfield.NativePreview");
    if (!domain) { fprintf(stderr, "mono_jit_init failed\n"); return 3; }
    MonoAssembly* assembly = mono_domain_assembly_open(domain, argv[1]);
    if (!assembly) { fprintf(stderr, "cannot open assembly %s\n", argv[1]); return 4; }
    char** managed_argv = (char**)calloc((size_t)argc + 1, sizeof(char*));
    if (!managed_argv) return 5;
    managed_argv[0] = (char*)"BetterEndfield.NativePreview";
    for (int i = 2; i < argc; i++) managed_argv[i - 1] = argv[i];
    int managed_argc = argc - 1;
    int result = mono_jit_exec(domain, assembly, managed_argc, managed_argv);
    mono_jit_cleanup(domain);
    return result;
}
