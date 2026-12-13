// Linux user-mode adapter for the unprivileged signature tests.
#define RVMODEL_BOOT
#define RVMODEL_DATA_BEGIN .pushsection .signature,"aw",@progbits; .balign 16;
#define RVMODEL_DATA_END .popsection;
#define RVMODEL_HALT \
    la a1, rvtest_sig_begin; \
    la a2, rvtest_sig_end; \
    sub a2, a2, a1; \
    li a0, 1; \
    li a7, 64; \
    ecall; \
    xor a0, a0, a2; \
    snez a0, a0; \
    li a7, 93; \
    ecall;

// Signatures are checked externally, consistent with the legacy RISCOF flow.
#define RVMODEL_IO_INIT
#define RVMODEL_IO_WRITE_STR(_reg, _str)
#define RVMODEL_IO_CHECK()
#define RVMODEL_IO_ASSERT_GPR_EQ(_scratch, _reg, _value)
#define RVMODEL_IO_ASSERT_SFPR_EQ(...)
#define RVMODEL_IO_ASSERT_DFPR_EQ(...)
#define RVMODEL_IO_ASSERT_VREG_EQ(...)
