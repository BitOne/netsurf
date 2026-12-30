; Rows of video pictures, written for flat assembler (FASM).
;
; This file is part of NetSurf, http://www.netsurf-browser.org/
; Licensed under the GNU General Public License, version 2.
;
; The processor needs SSE2. All functions follow the C convention and give the
; pixels of the C code in content/handlers/html/media_rows.c.

format ELF

section '.text' executable align 16

public media_row_stretch
public media_row_rgb

; void media_row_stretch(uint8_t *out, const uint8_t *in, const void *steps,
;		int count)
; Make a row with another width. For each eight samples of the new row the
; steps have eight places in the old one as 32 bit numbers, and then eight
; weights from 0 to 128 for the sample after each place as 16 bit numbers.
; The count is a multiple of eight, and the steps start at a multiple of 16.
align 16
media_row_stretch:
	push	ebp ebx esi edi
	mov	edi, [esp + 20]
	mov	esi, [esp + 24]
	mov	ebx, [esp + 28]
	pcmpeqw xmm7, xmm7
	movdqa	xmm6, xmm7
	psrlw	xmm7, 8
	psrlw	xmm6, 15
	psllw	xmm6, 6
align 16
.eight:
	mov	eax, [ebx]
	mov	edx, [ebx + 4]
	mov	ecx, [ebx + 8]
	mov	ebp, [ebx + 12]
	pinsrw	xmm0, [esi + eax], 0
	pinsrw	xmm0, [esi + edx], 1
	pinsrw	xmm0, [esi + ecx], 2
	pinsrw	xmm0, [esi + ebp], 3
	mov	eax, [ebx + 16]
	mov	edx, [ebx + 20]
	mov	ecx, [ebx + 24]
	mov	ebp, [ebx + 28]
	pinsrw	xmm0, [esi + eax], 4
	pinsrw	xmm0, [esi + edx], 5
	pinsrw	xmm0, [esi + ecx], 6
	pinsrw	xmm0, [esi + ebp], 7
	movdqa	xmm1, xmm0
	pand	xmm0, xmm7
	psrlw	xmm1, 8
	psubw	xmm1, xmm0
	pmullw	xmm1, [ebx + 32]
	paddw	xmm1, xmm6
	psraw	xmm1, 7
	paddw	xmm0, xmm1
	packuswb xmm0, xmm0
	movq	[edi], xmm0
	add	ebx, 48
	add	edi, 8
	sub	dword [esp + 32], 8
	jg	.eight
	pop	edi esi ebx ebp
	ret

; void media_row_rgb(uint32_t *out, const struct media_row *row, int count)
; Mix two rows of brightness and give them their colours. Each sample of
; colour is for two pixels. The row starts at a multiple of 16:
;	 0	eight times the weight of the second row, from 0 to 128
;	16	eight times the brightness that is black
;	32	eight times each of the factors for the brightness, for red
;		from V, green from U, green from V and blue from U, times 8192
;	112	addresses of the two rows of brightness, of U and of V
; The count is a multiple of eight.
align 16
media_row_rgb:
	push	ebp ebx esi edi
	mov	edi, [esp + 20]
	mov	ebp, [esp + 24]
	mov	esi, [ebp + 112]
	mov	ebx, [ebp + 116]
	mov	ecx, [ebp + 120]
	mov	edx, [ebp + 124]
	xor	eax, eax
align 16
.eight:
	pxor	xmm7, xmm7
	movq	xmm0, [esi + eax]
	punpcklbw xmm0, xmm7
	cmp	ebx, esi
	je	.mixed
	movq	xmm1, [ebx + eax]
	punpcklbw xmm1, xmm7
	psubw	xmm1, xmm0
	pmullw	xmm1, [ebp]
	paddw	xmm1, dqword [half]
	psraw	xmm1, 7
	paddw	xmm0, xmm1
.mixed:
	psubusw xmm0, [ebp + 16]
	psllw	xmm0, 8
	pmulhuw xmm0, [ebp + 32]
	paddw	xmm0, dqword [round]
	shr	eax, 1
	movd	xmm2, [ecx + eax]
	movd	xmm3, [edx + eax]
	add	eax, eax
	punpcklbw xmm2, xmm2
	punpcklbw xmm3, xmm3
	pxor	xmm4, xmm4
	pxor	xmm5, xmm5
	punpcklbw xmm4, xmm2
	punpcklbw xmm5, xmm3
	psubw	xmm4, dqword [middle]
	psubw	xmm5, dqword [middle]
	movdqa	xmm2, xmm4
	movdqa	xmm3, xmm5
	pmulhw	xmm3, [ebp + 48]
	pmulhw	xmm4, [ebp + 64]
	pmulhw	xmm5, [ebp + 80]
	pmulhw	xmm2, [ebp + 96]
	paddw	xmm3, xmm0
	paddw	xmm2, xmm0
	psubw	xmm0, xmm4
	psubw	xmm0, xmm5
	psraw	xmm3, 5
	psraw	xmm0, 5
	psraw	xmm2, 5
	packuswb xmm3, xmm3
	packuswb xmm0, xmm0
	packuswb xmm2, xmm2
	pcmpeqb xmm7, xmm7
	punpcklbw xmm3, xmm0
	punpcklbw xmm2, xmm7
	movdqa	xmm1, xmm3
	punpcklwd xmm3, xmm2
	punpckhwd xmm1, xmm2
	movdqa	[edi + eax * 4], xmm3
	movdqa	[edi + eax * 4 + 16], xmm1
	add	eax, 8
	cmp	eax, [esp + 28]
	jl	.eight
	pop	edi esi ebx ebp
	ret

section '.rodata' align 16

half	dw 8 dup 64
round	dw 8 dup 16
middle	dw 8 dup 32768
