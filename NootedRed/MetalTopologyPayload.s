// 25G342 gfx9_HwInfoInitData +0x10f。rdi=HwInfo，rsi=X5000 ABI，
// edx=每个 SA 的 CU，eax=分类标志，r8d=修订值，ecx=原能力位。
.ifndef topologyDevice
.set topologyDevice, 0
.endif
.ifndef topologyVector0
.set topologyVector0, 0x371a40 - 0x10f
.endif
.ifndef topologyVector1
.set topologyVector1, 0x371a30 - 0x10f
.endif
.text
.globl _metalTopology
_metalTopology:
    movl $4, %r11d
    .byte 0x66, 0x81, 0x3e
// 内部标签与入口共享 Mach-O atom，保留参考载荷的短跳转编码。
.globl _metalTopologyPCI
.alt_entry _metalTopologyPCI
_metalTopologyPCI:
    .short topologyDevice
    jne Lcopy
    cmpl $1, 0x90(%rsi)
    jne Lcopy
    movl 0x88(%rsi), %r9d
    cmpl $1, %r9d
    cmovel %r9d, %r11d

Lcopy:
    movl 0xa0(%rsi), %esi
    movl %esi, 0xa4(%rdi)
    leal -8(,%rdx,4), %esi
    movl %esi, 0xa8(%rdi)
    testl $0x70000, %eax
    je Linvalid
    movl 0xac(%rdi), %eax
    cmpl $0x13, %r8d
    ja Lvega12
    .byte 0xc5, 0xf8, 0x28, 0x05
.globl _metalTopologyRef0
.alt_entry _metalTopologyRef0
_metalTopologyRef0:
    .long topologyVector0 - (. - _metalTopology + 4)
    xorl %r9d, %r9d
    orl $0xc1, %eax
    jmp Lvega

Lvega12:
    cmpl $0x31, %r8d
    ja Lunknown
    .byte 0xc5, 0xf8, 0x28, 0x05
.globl _metalTopologyRef1
.alt_entry _metalTopologyRef1
_metalTopologyRef1:
    .long topologyVector1 - (. - _metalTopology + 4)
    xorl %r9d, %r9d
    cmpl $0x27, %r8d
    ja Lvega20
    movl $1, %r9d
    orl $0x1c2, %eax
    jmp Lvega
Lvega20:
    orl $0x1c4, %eax
Lvega:
    movl $0x8d, (%rdi)
    movl %r11d, 0x78(%rdi)
    vmovups %xmm0, 0x80(%rdi)
    movl $16, %esi
    testl %r9d, %r9d
    je Lcapabilities
    movl $8, %esi
    orl $2, %ecx
Lcapabilities:
    movl %esi, 0x90(%rdi)
    orl $0x4d, %ecx
    jmp Lstore
Lunknown:
    movl $0, (%rdi)
    orl $0x60, %eax
    andl $-0x4d, %ecx
    orl $0xc, %ecx
    jmp Lstore
Linvalid:
    andl $-0x41, %ecx
    movl %ecx, 0xa0(%rdi)
    jmp Ltotal
Lstore:
    movl %eax, 0xac(%rdi)
    movl %ecx, 0xa0(%rdi)
Ltotal:
    imull 0x78(%rdi), %edx
    imull 0x80(%rdi), %edx
    movl %edx, 0x64(%rdi)
    popq %rbp
    retq
    .fill 0x228 - 0x10f - (. - _metalTopology), 1, 0x90
.globl _metalTopologyEnd
.alt_entry _metalTopologyEnd
_metalTopologyEnd:
