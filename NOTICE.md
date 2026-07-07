# Legal Notice — Reverse Engineering & Third-Party Material

_Last updated: 2026-07-07 22:10 CEST_

## Original work

XMMx86 (the driver source under `rampage-jit/`, its build scripts, tests, and the
documentation in `docs/`) is original work, licensed under the [MIT License](LICENSE).

## Reverse engineering — scope and basis

Parts of this project document the **hardware register interfaces** of vintage (1985–1995)
ISA memory boards and PC motherboard chipsets, and the **behavioral models** of legacy DOS
memory-manager drivers. This information was obtained by:

- reading **open-source hardware emulator models** (primarily [86Box](https://86box.net)'s
  device sources) and publicly available **datasheets**, and
- **reverse engineering vendor DOS driver binaries for interoperability** — to determine the
  I/O register protocols needed for an independently written, compatible memory manager.

This falls within the interoperability exception of **Article 6 of EU Directive 2009/24/EC**
(the Software Directive) and comparable fair-use / interoperability provisions elsewhere. Only
the **information necessary to achieve interoperability** was extracted; no third-party source
or object code is copied into this project.

## No vendor binaries are distributed

**This repository contains no copyrighted vendor driver binaries, ROM images, or archives.**
The reverse-engineering records under `docs/re/` describe register maps and behavior in the
author's own words. To reproduce or extend the analysis you must obtain the relevant vendor
binaries yourself, from a source you are licensed to use.

If you believe any material here exceeds the interoperability basis above, please open an issue
and it will be reviewed promptly.

## Trademarks

Intel, AST, Everex, Boca, Lo-tech, Kingston, Chips & Technologies (C&T), VLSI, Headland, OPTi,
SiS, Texas Instruments, Forex, Zymos, and all other product and company names are trademarks or
registered trademarks of their respective owners. Their use here is nominative — to identify the
hardware a given interface targets — and does not imply any affiliation or endorsement.
