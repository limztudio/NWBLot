#ifndef SLANG_NEURAL_CONFIG_H_INCLUDED
#define SLANG_NEURAL_CONFIG_H_INCLUDED

// Neural module configuration - generated from slang-neural-config.h.in

// Directory name for the neural module relative to libslang location
#define SLANG_STANDARD_MODULE_DIR_NAME "slang-standard-module-2026.10.2"

// Installation destination for the neural module (for release packages)
#ifdef _WIN32
#define SLANG_STANDARD_MODULE_INSTALL_DIR "bin/slang-standard-module-2026.10.2"
#else
#define SLANG_STANDARD_MODULE_INSTALL_DIR "lib/slang-standard-module-2026.10.2"
#endif

// Module file name for the neural module
#define SLANG_NEURAL_MODULE_FILE_NAME "neural.slang-module"

#endif // SLANG_NEURAL_CONFIG_H_INCLUDED
