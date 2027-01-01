; Small KolibriOS program that loads the browser into its own memory.
; The kernel refuses program files over 16 MB, so the browser itself is in
; NETSURF.BIN next to this file. It is packed as one LZ4 block, the disk needs
; more time for the whole image than the processor for the unpacking.
; IMAGE_SIZE, PROGRAM_MEMORY and PROGRAM_START come from scripts/link.py,
; PACKED_SIZE from scripts/link-program.sh.
include "boot.inc"
use32
org 0
READ_PART       = 1048576
IMAGE_PLACE     = 0x10000
IMAGE_END       = IMAGE_PLACE + IMAGE_SIZE
; The packed bytes end a little after the image, so that the unpacked ones never
; reach those that are still needed.
PACKED_PLACE    = (IMAGE_END + IMAGE_SIZE / 255 + 64 - PACKED_SIZE) and not 15
PACKED_END      = PACKED_PLACE + PACKED_SIZE
BAR_WIDTH       = 256
BAR_HEIGHT      = 12
PAPER           = 0xF0F0F0
INK             = 0x303030
GROOVE          = 0xC8C8C8
FILLED          = 0x3A6EA5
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
        call    place_window
        call    draw_window
.read:
        mov     eax, 11
        int     0x40
        cmp     eax, 1
        jne     @f
        call    draw_window
@@:
        cmp     eax, 3
        je      .end
        call    draw_bar
        mov     ecx, PACKED_SIZE
        sub     ecx, [request.position]
        jz      .run
        cmp     ecx, READ_PART
        jbe     @f
        mov     ecx, READ_PART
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
        call    unpack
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

; Unpack the image and clear the memory after it. Copies are made in parts of 16
; bytes and can write up to 15 bytes more than needed.
unpack:
        mov     esi, PACKED_PLACE
        mov     edi, IMAGE_PLACE
align 16
.token:
        movzx   edx, byte [esi]
        inc     esi
        mov     ecx, edx
        shr     ecx, 4
        cmp     ecx, 15
        jne     .literals
.more_literals:
        movzx   eax, byte [esi]
        inc     esi
        add     ecx, eax
        cmp     eax, 255
        je      .more_literals
.literals:
        movdqu  xmm0, [esi]
        movdqu  [edi], xmm0
        add     esi, 16
        add     edi, 16
        sub     ecx, 16
        ja      .literals
        add     esi, ecx
        add     edi, ecx
        cmp     esi, PACKED_END
        jae     .clear
        movzx   ebx, word [esi]
        add     esi, 2
        and     edx, 15
        cmp     edx, 15
        jne     .match
.more_match:
        movzx   eax, byte [esi]
        inc     esi
        add     edx, eax
        cmp     eax, 255
        je      .more_match
.match:
        lea     ecx, [edx + 4]
        mov     eax, edi
        sub     eax, ebx
        cmp     ebx, 16
        jb      .near
.far:
        movdqu  xmm0, [eax]
        movdqu  [edi], xmm0
        add     eax, 16
        add     edi, 16
        sub     ecx, 16
        ja      .far
        add     edi, ecx
        jmp     .token
.near:
        mov     ebx, esi
        mov     esi, eax
        rep     movsb
        mov     esi, ebx
        jmp     .token
.clear:
        mov     ecx, PACKED_END + 16
        sub     ecx, edi
        xor     eax, eax
        rep     stosb
        ret

; Use the part of the screen that maximized windows use. The browser takes the
; window over when it is ready.
place_window:
        mov     eax, 48
        mov     ebx, 5
        int     0x40
        mov     ecx, eax
        shr     ecx, 16
        movzx   eax, ax
        sub     eax, ecx
        mov     [width], eax
        shl     ecx, 16
        add     ecx, eax
        mov     [window_x], ecx
        mov     ecx, ebx
        shr     ecx, 16
        movzx   ebx, bx
        sub     ebx, ecx
        mov     [height], ebx
        shl     ecx, 16
        add     ecx, ebx
        mov     [window_y], ecx
        ret

draw_window:
        pushad
        mov     eax, 12
        mov     ebx, 1
        int     0x40
        xor     eax, eax
        mov     ebx, [window_x]
        mov     ecx, [window_y]
        mov     edx, 0x73000000 + PAPER
        mov     edi, title
        int     0x40
        mov     eax, 13
        mov     ebx, [width]
        mov     ecx, [height]
        mov     edx, PAPER
        int     0x40
        mov     ebx, [width]
        shr     ebx, 1
        sub     ebx, text_size * 8
        shl     ebx, 16
        mov     bx, word [height]
        shr     bx, 1
        sub     bx, 60
        mov     ecx, 0x91000000 + INK
        mov     edx, text
        mov     eax, 4
        int     0x40
        mov     edx, GROOVE
        mov     eax, BAR_WIDTH
        call    fill_bar
        mov     eax, 12
        mov     ebx, 2
        int     0x40
        popad
        ret

draw_bar:
        mov     eax, [request.position]
        shr     eax, 8
        imul    eax, BAR_WIDTH
        xor     edx, edx
        mov     ecx, PACKED_SIZE shr 8
        div     ecx
        test    eax, eax
        jz      @f
        mov     edx, FILLED
        call    fill_bar
@@:
        ret

; Input: eax = width, edx = color.
fill_bar:
        mov     ebx, [width]
        shr     ebx, 1
        sub     ebx, BAR_WIDTH / 2
        shl     ebx, 16
        add     ebx, eax
        mov     ecx, [height]
        shr     ecx, 1
        shl     ecx, 16
        add     ecx, BAR_HEIGHT
        mov     eax, 13
        int     0x40
        ret

title   db      'NetSurf', 0
text    db      'Starting NetSurf', 0
text_size = $ - text - 1
name    db      'NETSURF.BIN', 0
name_size = $ - name
message db      'netsurf: cannot read NETSURF.BIN', 10, 0
request:
        dd      0
.position dd    0, 0
.size   dd      0
.buffer dd      PACKED_PLACE
        db      0
        dd      image_path
file_end:
align 4
cmdline rb      1024
path    rb      1024
window_x rd     1
window_y rd     1
width   rd      1
height  rd      1
image_path rb   1040
        rb      4096
stack_top:
        assert  $ < IMAGE_PLACE
        assert  PACKED_END + 16 <= PROGRAM_MEMORY
        assert  PACKED_PLACE >= IMAGE_PLACE
