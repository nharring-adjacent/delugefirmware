add_library(RTT STATIC
    SEGGER_RTT.c
    SEGGER_RTT_printf.c
    SEGGER_RTT_ASM_ARMv7M.S
)
target_include_directories(RTT PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

# Vendored SEGGER RTT uses an UNCACHED_MIRROR_OFFSET (0x40000000) pointer trick to
# bypass the data cache so the J-Link can see RTT writes without flushes. GCC's
# middle-end -Wstringop-overflow analyser can't model the memory mirror and reports
# spurious "writing N bytes into a region of size 0" warnings at offset 0x40000000
# from _SEGGER_RTT. Lexical `#pragma GCC diagnostic ignored` doesn't suppress these
# because the warning is emitted post-inlining/post-optimisation, after the lexical
# context is gone (GCC bug family around PR53431/PR89071). File-level disable is the
# only working suppression. The rest of the codebase still has -Wstringop-overflow
# active — only this third-party file is excused.
target_compile_options(RTT PRIVATE -Wno-stringop-overflow)
