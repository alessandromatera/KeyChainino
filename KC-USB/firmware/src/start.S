/*
 * start.S — the CH592's start: the vector table at the flash's first address, and the reset's code up to
 * main(). In every build on the chip (the games, the test builds, the photo firmware, the bootloader);
 * the linker script is src/ch592.ld.
 *
 * The vector table (datasheet 3.3, table 3-1): word 0 is where the chip starts, a jump to reset; the
 * others are the handlers' addresses (mtvec mode 3, below: the chip reads the address from the table).
 * A handler is any function of that name (extern "C"; the firmware's are KC_ISR, chip.h); a name nobody
 * defines is DefaultIRQHandler, a loop. Word 4 is 0xF3F9BDA9, as WCH's own start-up for the chip has it
 * (reserved in the datasheet); words the datasheet reserves are 0.
 *
 * The reset, before main(): gp and sp, .bss zeroed, .highcode and .data copied from the flash (whole
 * words, the linker script's symbols), then the core: CSR 0xBC0 = 0x1F (as WCH's start-up: not in the
 * datasheet), mstatus MPP = machine, MPIE and MIE on, mtvec = the table with mode 3 (absolute addresses,
 * an entry per number, 3.4.2), SysTick counting at HCLK/8 (CTLR = 1: on, no interrupt, 3.4.4), and mret
 * into main(), so main() starts in machine mode with interrupts on. Interrupts don't nest:
 * INTSYSCR (CSR 0x804) keeps its reset value 0, nesting and hardware stacking off (3.4.2), so the scan's and
 * the sound's handlers can read-modify-write the same port registers, neither preempting the other. The
 * clock is still the reset's (6.4 MHz): the firmware sets its own with clockInit() (chip.h), in hw::init() and the bootloader's main.
 *
 * Nothing runs static constructors (the linker script fails the link if there are any).
 */

	.section .init, "ax", @progbits
	.option push
	.option norvc                 /* the jump is a 4-byte word like the others */
	.option norelax               /* and nothing in front of it (an alignment nop for the linker to relax) */
	.balign 4
	.globl InterruptVector
InterruptVector:
	j reset                       /*  0: where the chip starts */
	.word 0                       /*  1 */
	.word NMI_Handler             /*  2: NMI */
	.word HardFault_Handler       /*  3: EXC, every fault and exception */
	.word 0xF3F9BDA9              /*  4 */
	.word Ecall_M_Mode_Handler    /*  5: ECALL-M */
	.word 0                       /*  6 */
	.word 0                       /*  7 */
	.word Ecall_U_Mode_Handler    /*  8: ECALL-U */
	.word Break_Point_Handler     /*  9: BREAKPOINT */
	.word 0                       /* 10 */
	.word 0                       /* 11 */
	.word SysTick_Handler         /* 12: SysTick */
	.word 0                       /* 13 */
	.word SW_Handler              /* 14: SWI */
	.word 0                       /* 15 */
	.word TMR0_IRQHandler         /* 16: TMR0 */
	.word GPIOA_IRQHandler        /* 17: GPIO_A */
	.word GPIOB_IRQHandler        /* 18: GPIO_B */
	.word SPI0_IRQHandler         /* 19: SPI0 */
	.word BB_IRQHandler           /* 20: BLEB, the radio's baseband */
	.word LLE_IRQHandler          /* 21: BLEL, the radio's link layer */
	.word USB_IRQHandler          /* 22: USB */
	.word 0                       /* 23 */
	.word TMR1_IRQHandler         /* 24: TMR1 */
	.word TMR2_IRQHandler         /* 25: TMR2 */
	.word UART0_IRQHandler        /* 26: UART0 */
	.word UART1_IRQHandler        /* 27: UART1 */
	.word RTC_IRQHandler          /* 28: RTC */
	.word ADC_IRQHandler          /* 29: ADC */
	.word I2C_IRQHandler          /* 30: I2C */
	.word PWMX_IRQHandler         /* 31: PWMX */
	.word TMR3_IRQHandler         /* 32: TMR3 */
	.word UART2_IRQHandler        /* 33: UART2 */
	.word UART3_IRQHandler        /* 34: UART3 */
	.word WDOG_BAT_IRQHandler     /* 35: WDOG_BAT */
	.option pop

	.section .text.reset, "ax", @progbits
	.balign 2
reset:
	/* gp before anything relaxes an address against it */
	.option push
	.option norelax
	la gp, __global_pointer$
	.option pop
	la sp, _eusrstack

	/* .bss: zeroed */
	la a0, _sbss
	la a1, _ebss
	bgeu a0, a1, 2f
1:	sw zero, 0(a0)
	addi a0, a0, 4
	bltu a0, a1, 1b
2:
	/* .highcode: the code that runs from RAM, from its copy in the flash */
	la a0, _highcode_lma
	la a1, _highcode_vma_start
	la a2, _highcode_vma_end
	bgeu a1, a2, 2f
1:	lw a3, 0(a0)
	sw a3, 0(a1)
	addi a0, a0, 4
	addi a1, a1, 4
	bltu a1, a2, 1b
2:
	/* .data: the variables' first values, from the flash */
	la a0, _data_lma
	la a1, _data_vma
	la a2, _edata
	bgeu a1, a2, 2f
1:	lw a3, 0(a0)
	sw a3, 0(a1)
	addi a0, a0, 4
	addi a1, a1, 4
	bltu a1, a2, 1b
2:
	/* the core */
	li a3, 0x1F
	csrw 0xBC0, a3
	li a3, 0x1888                 /* MPP = 11 (machine), MPIE, MIE */
	csrs mstatus, a3
	la a3, InterruptVector
	ori a3, a3, 3
	csrw mtvec, a3
	li a5, 0xE000F000             /* SysTick CTLR */
	li a4, 1
	sw a4, 0(a5)

	la a5, main
	csrw mepc, a5
	mret

/* Every handler nobody defines: a loop (the watchdog, if it is on, restarts the chip). */
	.section .text.DefaultIRQHandler, "ax", @progbits
	.balign 2
	.globl DefaultIRQHandler
	.weak NMI_Handler, HardFault_Handler, Ecall_M_Mode_Handler, Ecall_U_Mode_Handler, Break_Point_Handler
	.weak SysTick_Handler, SW_Handler, TMR0_IRQHandler, GPIOA_IRQHandler, GPIOB_IRQHandler, SPI0_IRQHandler
	.weak BB_IRQHandler, LLE_IRQHandler, USB_IRQHandler, TMR1_IRQHandler, TMR2_IRQHandler, UART0_IRQHandler
	.weak UART1_IRQHandler, RTC_IRQHandler, ADC_IRQHandler, I2C_IRQHandler, PWMX_IRQHandler, TMR3_IRQHandler
	.weak UART2_IRQHandler, UART3_IRQHandler, WDOG_BAT_IRQHandler
DefaultIRQHandler:
NMI_Handler:
HardFault_Handler:
Ecall_M_Mode_Handler:
Ecall_U_Mode_Handler:
Break_Point_Handler:
SysTick_Handler:
SW_Handler:
TMR0_IRQHandler:
GPIOA_IRQHandler:
GPIOB_IRQHandler:
SPI0_IRQHandler:
BB_IRQHandler:
LLE_IRQHandler:
USB_IRQHandler:
TMR1_IRQHandler:
TMR2_IRQHandler:
UART0_IRQHandler:
UART1_IRQHandler:
RTC_IRQHandler:
ADC_IRQHandler:
I2C_IRQHandler:
PWMX_IRQHandler:
TMR3_IRQHandler:
UART2_IRQHandler:
UART3_IRQHandler:
WDOG_BAT_IRQHandler:
1:	j 1b
