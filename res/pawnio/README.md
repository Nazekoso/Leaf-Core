# PawnIO module (third party)

`AMDFamily17.bin` is the signed AMD family 17h/19h/1Ah module from the official PawnIO.Modules
release 0.2.12 (https://github.com/namazso/PawnIO.Modules/releases/tag/0.2.12, release_0_2_12.zip,
SHA-256 of the zip 09698897ce19b92f1043a2e322cfcf0b1fe823e0b576971b178a65244fb0af9d).
SHA-256 of the module: dae74615761b78bdf064dfb3e136252ddcc6fc727d88f14738d0e5800d427a91

License: LGPL-2.1 (see COPYING). Leaf Core embeds it unmodified as data (RCDATA) and hands it to
the PawnIO driver, which must be installed separately (https://github.com/namazso/PawnIO.Setup).
Leaf Core only calls its `ioctl_read_smn` function to read the CPU temperature register.
