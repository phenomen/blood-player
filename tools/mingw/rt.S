// Stack probes, normally from vcruntime or libgcc: touch each page between the stack pointer and rax bytes below it.
    .text
    .globl __chkstk
    .globl ___chkstk_ms
__chkstk:
___chkstk_ms:
    pushq %rcx
    pushq %rax
    leaq 24(%rsp), %rcx
1:  cmpq $0x1000, %rax
    jb 2f
    subq $0x1000, %rcx
    orq $0, (%rcx)
    subq $0x1000, %rax
    jmp 1b
2:  subq %rax, %rcx
    orq $0, (%rcx)
    popq %rax
    popq %rcx
    ret
// The marker MSVC objects use to say they hold floating point code.
    .data
    .globl _fltused
_fltused:
    .long 0x9875
