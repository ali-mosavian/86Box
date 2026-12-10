# 3dfx test matrix: every Voodoo register and command, and which guest case reaches it

`voodoo-matrix.tsv` lists the registers of Voodoo Graphics, Voodoo2, Banshee and Voodoo3 from each chip's register
map, plus the PCI configuration registers, the Banshee 2D commands and the CMDFIFO packets. It ties the
specifications and the chip reference (`doc/hardware/3dfx-voodoo.md`) to the guest programs beside it (`tdreg/`,
`tdglide/`). Rows without a case are the work list for those programs.

## Columns

| column | meaning |
| --- | --- |
| `id` | area prefix and number; numbers can move when rows are added |
| `area` | `pci`; `init`, `dac`, `video` (init and video registers); `3d` and `tex` (SST-1 and Voodoo2 FBI and TREX); `cmdfifo`, `blt` (Voodoo2); `2d`, `3d-h3`, `cmd` (Banshee and Voodoo3 2D, 3D, AGP and CMDFIFO blocks); `2d-cmd`, `cmdfifo-pkt` |
| `chips` | `V1 V2 BANSHEE V3`: chips whose register map has it |
| `feature` | register, its access (`R`, `W`, `R/W`) and what it does, or the command |
| `source` | the specification and its table; a driver function where one decides |
| `status` | `implemented`: a case holds it to its source; `unverified`: no case checks it yet; a gap is named in the chip reference |
| `cases` | guest case ids, as shell globs, that check the row |
| `program` | `reg` (`tdreg`: registers and commands, no driver), `glide` (`tdglide`: through 3dfx's Glide) |
| `key` | `r:` SST-1 and Voodoo2 registers; `io:` Banshee and Voodoo3 I/O registers; `2d:`, `3d:`, `cmd:` their 2D, 3D and AGP/CMDFIFO blocks; `pci:` configuration space; `pkt:` CMDFIFO packet types |

## How cases are listed

- By hand, after reading the case's source: `tdreg` cases name the register they read or write.
- `tdglide` reaches most of the 3D registers through Glide. Its cases join rows once a Voodoo register trace shows
  which registers each case writes; until then `tdglide` rows stay unverified.
