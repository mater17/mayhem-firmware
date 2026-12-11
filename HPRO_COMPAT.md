# HackRF Pro v2.4.0.4 reference compatibility build

**Analysis only. Do not flash or copy these reference binaries to the device.**

The upstream nightly of 2026-09-20 (a88ba6d9a8423cc72668344b7f8aef51d401ab19) is the base named in the vendor's release notes. Build for PRALINE using GCC 9.2.1 and VERSION_STRING=n_260920. No firmware, linker, external app exporter, or version-check modifications are made. The Docker dependency installation is taken from the previously successful custom app builds.

Vendor binaries are not uploaded here. The comparison report uses measured header fields and SHA-256 digests only. The vendor tag v2.4.0.4 points to an older August commit, so this reference is not assumed to be the exact vendor source.

Collect calculator.ppma, adsbrx.ppma, application.elf, application.map, symbol table, firmware image, compiler/submodule information, and comparison.txt. A mismatch in SHA-256 can also reflect version strings and build dates; further instruction and address comparison is necessary. Do not bypass the version check.
