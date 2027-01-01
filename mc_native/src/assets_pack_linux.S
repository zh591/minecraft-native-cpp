.section .rodata
.global _binary_assets_pack_start
.global _binary_assets_pack_end
.balign 16
_binary_assets_pack_start:
.incbin "assets_pack.bin"
_binary_assets_pack_end:
.section .note.GNU-stack,"",@progbits
