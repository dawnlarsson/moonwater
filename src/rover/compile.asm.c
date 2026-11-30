/*
        The assembly of src/rover/compile.c, which includes this file at the
        spot the macro below stood and keeps only C:
          - ROVER_IMAGE(name) : one image rule file, src/rover/examples/NAME.rover,
                                carried in the program's read-only data as
                                rover_image_NAME (the file's bytes and a
                                closing zero), by an .incbin of the build's
                                own working directory
*/
#ifndef MOONWATER_ROVER_COMPILE_ASM_C
#define MOONWATER_ROVER_COMPILE_ASM_C

#define ROVER_IMAGE(name)                                                                                      \
        __asm__(".pushsection .rodata\n.globl rover_image_" #name "\nrover_image_" #name                       \
                ":\n.incbin \"src/rover/examples/" #name ".rover\"\n.byte 0\n.popsection\n");                  \
        extern const char rover_image_##name[];

#endif /* MOONWATER_ROVER_COMPILE_ASM_C */
