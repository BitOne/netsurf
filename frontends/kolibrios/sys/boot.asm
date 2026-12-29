; Small KolibriOS program that loads the browser into its own memory.
; The kernel refuses program files over 16 MB, so the browser itself is in
; NETSURF.BIN next to this file. IMAGE_SIZE, PROGRAM_MEMORY and PROGRAM_START come from
; scripts/link.py.
include "boot.inc"
use32
org 0
        db      'MENUET02'
        dd      1, start, file_end, PROGRAM_MEMORY, stack_top, cmdline, path

start:
        mov     esi, path
        mov     edi, image_path
        mov     edx, edi
.copy:
        lodsb
        stosb
        cmp     al, '/'
        jne     .next
        mov     edx, edi
.next:
        test    al, al
        jnz     .copy
        mov     edi, edx
        mov     esi, name
        mov     ecx, name_size
        rep     movsb
.read:
        mov     ecx, IMAGE_SIZE
        sub     ecx, [request.position]
        jz      .run
        cmp     ecx, 4194304
        jbe     @f
        mov     ecx, 4194304
@@:
        mov     [request.size], ecx
        mov     eax, 70
        mov     ebx, request
        int     0x40
        test    eax, eax
        jnz     .failed
        add     [request.position], ebx
        add     [request.buffer], ebx
        jmp     .read
.run:
        push    path
        push    cmdline
        push    0
        jmp     dword PROGRAM_START
.failed:
        mov     ebx, 1
        mov     esi, message
.write:
        lodsb
        test    al, al
        jz      .end
        mov     cl, al
        mov     eax, 63
        int     0x40
        jmp     .write
.end:
        or      eax, -1
        int     0x40

name    db      'NETSURF.BIN', 0
name_size = $ - name
message db      'netsurf: cannot read NETSURF.BIN', 10, 0
request:
        dd      0
.position dd    0, 0
.size   dd      0
.buffer dd      0x10000
        db      0
        dd      image_path
file_end:
align 4
cmdline rb      1024
path    rb      1024
image_path rb   1040
        rb      4096
stack_top:
        assert  $ < 0x10000
