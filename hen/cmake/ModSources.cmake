# Sources of the native mod loader on Switch 2 (included by the top-level CMakeLists after DUSK_INTERNAL_FILES is
# known). NativeModule comes from switch_native_module.cpp (the ELF loader) instead of upstream's dlopen version.
list(REMOVE_ITEM DUSK_INTERNAL_FILES src/dusk/mods/loader/native_module.cpp)
list(APPEND DUSK_INTERNAL_FILES
    src/dusk/switch_native_module.cpp
    src/dusk/switch_native_loader.cpp
    src/dusk/switch_elf_memory.cpp
    src/dusk/switch_builtin_mods_stub.cpp
    src/dusk/mods/loader/boot_guard.cpp
    src/dusk/mods/loader/elf_loader.cpp
    src/dusk/mods/loader/elf_runtime_policy.cpp
    src/dusk/mods/loader/elf_image_runtime.c
    src/dusk/mods/loader/image_symbols.cpp
    src/dusk/mods/loader/glibc_abi.cpp  # linux_ctype/linux_fstream (glibc streams) wait for step 4
    src/dusk/mods/loader/mod_services.cpp)

# switch_native_module.cpp is the NativeModule that runs the ELF loader; without this it throws "have to be compiled in".
set_source_files_properties(src/dusk/switch_native_module.cpp PROPERTIES COMPILE_DEFINITIONS ALEKS2_NATIVE_MOD_LOADER=1)
