# Cross-compiles with clang-cl against an MSVC sysroot. MSVC's ABI is required: Lua errors longjmp into REFramework's
# Lua, and a mingw-w64 build crashes.
set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)

if (NOT MSVC_SYSROOT)
    set(MSVC_SYSROOT "$ENV{MSVC_SYSROOT}")
endif()
if (NOT IS_DIRECTORY "${MSVC_SYSROOT}/VC")
    message(FATAL_ERROR "Set MSVC_SYSROOT to a directory with VC/Tools/MSVC and \"Windows Kits/10\"")
endif()
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES MSVC_SYSROOT)

set(CMAKE_C_COMPILER clang-cl)
set(CMAKE_CXX_COMPILER clang-cl)
set(CMAKE_C_COMPILER_TARGET x86_64-pc-windows-msvc)
set(CMAKE_CXX_COMPILER_TARGET x86_64-pc-windows-msvc)
set(CMAKE_LINKER lld-link)
set(CMAKE_AR llvm-lib)
set(CMAKE_RC_COMPILER llvm-rc)
set(CMAKE_MT llvm-mt)

set(CMAKE_C_FLAGS_INIT "/winsysroot \"${MSVC_SYSROOT}\"")
set(CMAKE_CXX_FLAGS_INIT "/winsysroot \"${MSVC_SYSROOT}\"")
foreach(kind EXE SHARED MODULE)
    set(CMAKE_${kind}_LINKER_FLAGS_INIT "/winsysroot:\"${MSVC_SYSROOT}\"")
endforeach()
