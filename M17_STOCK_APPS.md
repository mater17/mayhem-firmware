# Stock n_261211 app-only build

Target: HackRF Pro / PRALINE, official nightly-tag-2026-12-11, commit 5a2d755e436bfb364c1058334e7387ba322cc96a, VERSION_STRING=n_261211.

This branch retains all three migrated apps from dev/n261211-apps. That branch's normal build changes the M0 link layout; simply matching VERSION_MD5 is not sufficient. This workflow builds the unmodified upstream firmware separately and requires a byte-identical official reference. Each app's object files are then linked independently against the original reference ELF symbol addresses, not those of the custom M0 firmware. The app's own code and static data live in its assigned RAM and its original upstream M4 image is bundled. The 4-byte checksum guard prevents the bundled image checksum from overwriting the app header.

The workflow releases an APPS-only artifact only when all checks succeed. No firmware is packaged for flashing. No loader check is removed or bypassed. Static checks are not equivalent to device testing.

If the reference differs or an app cannot resolve against stock symbols, inspect the diagnostics; do not install an app from an unverified build. Existing official firmware and apps should be retained.

## Reproducible build timestamp

Official release artifact 16471324328 (SHA256 02a9f38cedcea11d699525880f445c6f709d554cc16f9a8116573bf95e9f7abc) contains shell build date `Dec 11 2026` at 0xBBB0F and time `00:15:18` at 0xBBB36. The first reference attempt differed in seven M0 bytes, first at 0xBBB14 within that date. Set SOURCE_DATE_EPOCH to the official timestamp for the unmodified reference build. Keep the full exact-byte comparison gate unchanged; this is a reproducibility fix, not a version or comparison bypass.

## Link input fix

Run 48985894422 proved the full official 4 MiB firmware exactly matches the unmodified rebuilt image. All six custom C++ compilation steps succeeded. The independent linker then failed because CMake produced `.cpp.obj` rather than `.cpp.o`. Both supported object suffixes are now checked explicitly for each translation unit. All three independent link checks are attempted, but only a complete passing package is published. On failure, preserve verified reference ELF and app objects as diagnostic inputs to permit link-only iteration without rebuilding firmware. No reference-verification checks are relaxed.

## Stock-only LTO compatibility layer

Run 49018928040 reproduced the full stock image exactly again and compiled all six app translation units. Independent relinking failed because some stock functions were inlined or specialised by link-time optimisation. Supply only those missing definitions, based on the pinned upstream implementations, in tools/stock_compat. Retained stock baseband message and LCD scroll helpers were inspected in the verified ELF and disassembly; their full symbol names, address, size and function type are checked before use. Do not alias constant-propagation clones. Reuse the exact stock ELF and existing app objects from artifact 16636074718, compile only three small compatibility objects using the original CMake flags, and link again. This workflow intentionally depends on that immutable run artifact; after it expires, a fresh reference and object build is necessary. All previous firmware equality and complete-package gates remain in place. Hardware testing remains necessary.

## Fix for boot HardFault on WiFi Analyzer and Looking Glass Plus

The device test confirmed BLE RX Plus starts but both PSPE applications immediately HardFault. Inspection of the actual successful run's PPMA headers and ELF section reports shows both PSPE apps specify a load address of 0x10084a04 while their ELF .app section and header symbol were linked at 0x10084a08 (alignment 8). objcopy does not include the four bytes before the section, so the loader placed all code four bytes below its linked address. BLE RX Plus had matching origin and VMA 0x10084d90. Round the origin up to 8 bytes and enforce equality of .app VMA, header symbol, loader address, section size, and RAM bounds before packaging. BLE remains at its existing origin. This addresses a proven packaging defect; hardware testing is still required.
