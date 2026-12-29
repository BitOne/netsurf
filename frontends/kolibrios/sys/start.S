.text
.globl kos_start
kos_start:
    cld
    fninit
    ldmxcsr default_mxcsr
    movl 4(%esp), %eax
    movl %eax, cmdline_address
    movl 8(%esp), %eax
    movl %eax, path_address
    movl $boot_stack_top, %esp
    call copy_parameters
    call main
1:  jmp 1b

copy_parameters:
    movl cmdline_address, %esi
    movl $cmdline, %edi
    movl $256, %ecx
    rep movsl
    movl path_address, %esi
    movl $app_path, %edi
    movl $256, %ecx
    rep movsl
    ret

.globl __kos_syscall
__kos_syscall:
    pushal
    cld
    pushl %esp
    call linux_syscall
    addl $4, %esp
    movl %eax, 28(%esp)
    popal
    ret

.globl clone_entry
clone_entry:
    cld
    fninit
    ldmxcsr default_mxcsr
    pushl %esp
    call clone_start
    addl $4, %esp
    popal
    ret

.globl kernel_thread_entry
kernel_thread_entry:
    cld
    fninit
    call kernel_thread_start
1:  jmp 1b

.globl exception_entry
exception_entry:
    pushal
    cld
    pushl %esp
    call report_exception
1:  jmp 1b

.globl enter_program
enter_program:
    movl 4(%esp), %eax
    movl 8(%esp), %esp
    xorl %ebp, %ebp
    jmp *%eax

.globl call_on_stack
call_on_stack:
    movl 4(%esp), %eax
    movl 8(%esp), %esp
    call *%eax
1:  jmp 1b

.globl unlock_and_die
unlock_and_die:
    movl 4(%esp), %ecx
    movl 8(%esp), %edx
    movl $0, (%edx)
    movl $0, (%ecx)
    movl $-1, %eax
    int $0x40
1:  jmp 1b

.section .rodata
default_mxcsr: .long 0x1f80

.bss
.balign 16
.skip 65536
boot_stack_top:
.globl cmdline, app_path
cmdline: .skip 1024
app_path: .skip 1024
cmdline_address: .skip 4
path_address: .skip 4
.section .note.GNU-stack,"",@progbits
