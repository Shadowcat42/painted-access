; Forwarding stubs for the 17 exports of the system version.dll.
; Each stub jumps through a pointer filled in by version_proxy.cpp, so argument registers and the
; stack are untouched and no signatures are needed. Export names are mapped in version.def.

STUB MACRO name
    EXTERN e33_real_&name:QWORD
    PUBLIC e33_proxy_&name
e33_proxy_&name PROC
    jmp QWORD PTR [e33_real_&name]
e33_proxy_&name ENDP
ENDM

.code
STUB GetFileVersionInfoA
STUB GetFileVersionInfoByHandle
STUB GetFileVersionInfoExA
STUB GetFileVersionInfoExW
STUB GetFileVersionInfoSizeA
STUB GetFileVersionInfoSizeExA
STUB GetFileVersionInfoSizeExW
STUB GetFileVersionInfoSizeW
STUB GetFileVersionInfoW
STUB VerFindFileA
STUB VerFindFileW
STUB VerInstallFileA
STUB VerInstallFileW
STUB VerLanguageNameA
STUB VerLanguageNameW
STUB VerQueryValueA
STUB VerQueryValueW

END
