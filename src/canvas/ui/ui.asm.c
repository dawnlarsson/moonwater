/*
        Moonwater Canvas UI kit: the assembly of ui.c's piece-tree reader, in x86-64.

          - doc_read : the walk of the document's piece tree for a read that lies in one piece (a byte, which doc_byte asks
                       for, or a copy of the bytes), and a jump to doc_read_span, the C walk, for a read that crosses pieces

        ui.c includes this file where the routine goes, inside its #if X64, and keeps the C of it: the declaration, the check
        of the layout the walk reads (struct doc and struct doc_node) and doc_read_span's loop.

        The library's pixel loops are in lib.c; ui_text_blit.asm.c and ui_box_aa.asm.c are the kit's text and box routines.
*/
#ifndef MOONWATER_CANVAS_UI_ASM_H
#define MOONWATER_CANVAS_UI_ASM_H

#if !X64
#error "src/canvas/ui/ui.asm.c: requires x86-64"
#endif

__asm__(
    ASM_FUNC(doc_read)
    "push %rsi\n"                                             // at, for the C walk
    "push %rbx\n   push %rbp\n   push %r12\n   push %r13\n   push %r14\n   push %r15\n"
    "mov %rdi, %rbp\n   mov %rsi, %r14\n   mov %rdx, %r15\n   mov %rcx, %rbx\n" // rbp: the document, r14: the offset, r15: into, rbx: count
    "test %rbx, %rbx\n   jz .Ldoc_read_none\n"
    "mov 40(%rbp), %r12\n   mov 64(%rbp), %r13d\n"        // r12: the nodes, r13: the tree
    ".Ldoc_read_level:\n"
    "test %r13d, %r13d\n   jz .Ldoc_read_none\n"          // past the end: nothing
    "lea (%r13,%r13,4), %rax\n   shl $4, %rax\n   add %r12, %rax\n" // rax: the node, 80 bytes each
    "mov 0(%rax), %ecx\n"                                  // ecx: left
    // A missing child is nodes[0], all zero, so its subtree is nothing bytes.
    "lea (%rcx,%rcx,4), %r11\n   shl $4, %r11\n   add %r12, %r11\n" // r11: the left node
    "mov 40(%r11), %r10\n"                                 // r10: before, the left subtree's bytes
    "cmp %r10, %r14\n   jb .Ldoc_read_left\n"              // offset < before: the piece is in the left subtree
    "mov 12(%rax), %esi\n   add %r10, %rsi\n"              // rsi: before + length
    "cmp %rsi, %r14\n   jb .Ldoc_read_found\n"             // offset < before + length: this piece
    "sub %rsi, %r14\n"
    "mov 4(%rax), %r13d\n"                                 // right
    "jmp .Ldoc_read_level\n"
    ".Ldoc_read_left:\n"
    "mov %ecx, %r13d\n"
    "jmp .Ldoc_read_level\n"
    ".Ldoc_read_found:\n"
    "sub %r10, %r14\n"                                     // the offset within the piece
    "mov 12(%rax), %esi\n   sub %r14, %rsi\n"              // what the piece has from there
    "cmp %rbx, %rsi\n   jb .Ldoc_read_span\n"              // the count runs past the piece: the C walk
    "mov 0(%rbp), %rsi\n   mov 16(%rbp), %rdx\n"           // the original and the added buffer
    "cmpb $0, 36(%rax)\n   cmovne %rdx, %rsi\n"            // the piece's buffer
    "add 16(%rax), %rsi\n   add %r14, %rsi\n"              // + its start + the offset: the bytes
    "cmp $1, %rbx\n   jne .Ldoc_read_copy\n"               // a byte, which doc_byte asks for: no call
    "movzbl (%rsi), %ecx\n   mov %cl, (%r15)\n   mov $1, %eax\n"
    "jmp .Ldoc_read_out\n"
    ".Ldoc_read_copy:\n"
    "mov %r15, %rdi\n   mov %rbx, %rdx\n"
    "call memory_copy\n"
    "mov %rbx, %rax\n"
    "jmp .Ldoc_read_out\n"
    ".Ldoc_read_none:\n"
    "xor %eax, %eax\n"
    ".Ldoc_read_out:\n"
    "pop %r15\n   pop %r14\n   pop %r13\n   pop %r12\n   pop %rbp\n   pop %rbx\n"
    "add $8, %rsp\n"
    ASM_RET
    ".Ldoc_read_span:\n"
    "mov %rbp, %rdi\n   mov 48(%rsp), %rsi\n   mov %r15, %rdx\n   mov %rbx, %rcx\n"
    "pop %r15\n   pop %r14\n   pop %r13\n   pop %r12\n   pop %rbp\n   pop %rbx\n"
    "add $8, %rsp\n"
    "jmp doc_read_span\n"
    ASM_END(doc_read)
);

#endif /* MOONWATER_CANVAS_UI_ASM_H */
