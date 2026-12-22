.text
.p2align 2
.global map3d_mesh_end
.hidden map3d_mesh_end
.type map3d_mesh_end,%function
// (native function, output, tessellator, const char* label); native AAPCS64 sret in x8.
map3d_mesh_end:
    mov x16, x0
    mov x8, x1
    mov x0, x2
    mov x1, x3
    mov w2, #19
    mov w3, wzr
    br x16
.size map3d_mesh_end, .-map3d_mesh_end
.section .note.GNU-stack,"",%progbits
