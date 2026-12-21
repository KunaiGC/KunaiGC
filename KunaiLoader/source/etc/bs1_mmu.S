// Recreate the MMU state the boot ROM's BS1 leaves for BS2, which assumes it.
// Run through libogc2's __realmode with external interrupts disabled.
//
// BS2's first call from main invalidates every BAT except [DI]BAT0 and DBAT1.
// libogc2 maps MEM1 as 16 MiB in BAT0 plus 8 MiB at 0x81000000 in BAT2, so
// BS2 would unmap its own code at 0x81300000 and fault before it installs
// exception handlers. BS1 instead maps 256 MiB in each of these BATs.
	.text
	.globl	bs1_mmu
bs1_mmu:
	li	0,0
	mtibatu	0,0
	mtibatu	1,0
	mtibatu	2,0
	mtibatu	3,0
	mtdbatu	0,0
	mtdbatu	1,0
	mtdbatu	2,0
	mtdbatu	3,0
	isync

	// [DI]BAT0: 256 MiB at 0x80000000, physical 0, cached, read/write
	lis	3,0x8000
	addi	3,3,0x1fff
	li	4,0x0002
	mtibatl	0,4
	mtibatu	0,3
	mtdbatl	0,4
	mtdbatu	0,3

	// DBAT1: 256 MiB at 0xC0000000, physical 0, cache-inhibited and guarded
	lis	3,0xc000
	addi	3,3,0x1fff
	li	4,0x002a
	mtdbatl	1,4
	mtdbatu	1,3
	isync

	// Return to the caller with address translation enabled again.
	mfmsr	3
	ori	3,3,0x30
	mtsrr1	3
	mflr	3
	mtsrr0	3
	rfi
