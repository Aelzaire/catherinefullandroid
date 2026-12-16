// Resources the Linux build embeds with .incbin (Source/tools/build_linux.py) that the Android build uses too.
    .section .rodata
    .balign 16
    .globl catherine_dev_checkpoints_start, catherine_dev_checkpoints_end
    .hidden catherine_dev_checkpoints_start, catherine_dev_checkpoints_end
catherine_dev_checkpoints_start:
    .incbin "Source/resources/dev-checkpoints.pak"
catherine_dev_checkpoints_end:
    .section .note.GNU-stack,"",@progbits
